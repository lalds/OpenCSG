#include "realtimecsg/recovered_scene.h"
#include <algorithm>
#include <cmath>
#include <memory>
#include <limits>
#include <set>
#include <stdexcept>
#include <chrono>
#include <cstdlib>
#include <iostream>
#include <string>

namespace realtimecsg::recovered {
namespace {
bool finite(Vector3 v) { return std::isfinite(v.x)&&std::isfinite(v.y)&&std::isfinite(v.z); }
double distance(const Plane& p,Vector3 v) { return (double(p.normal.x)*v.x+double(p.normal.y)*v.y)+double(p.normal.z)*v.z-p.distance; }
struct BrushScratch {
    std::vector<PolygonRecord> polygons;
    std::vector<HalfEdgeRecord> edges;
    std::vector<EdgeLinkRecord> links;
    std::vector<Vector3> vertices;
    std::vector<Plane> planes;
    BrushMemoryView memory;
    SurfaceView surfaces{};
    Vector3 lower{},upper{};
    BrushScratch(const SceneBrushInput& source,const SceneBuildInput& limits) {
        if (source.vertexCount<=0 || source.edgeCount<=0 || source.polygonCount<=0 || source.surfaceCount<=0
            || !source.vertices || !source.edges || !source.polygons || !source.surfaces)
            throw std::invalid_argument("Missing closed convex brush data");
        if (source.vertexCount>limits.maxBrushVertices || source.edgeCount>limits.maxBrushEdges || source.polygonCount>limits.maxBrushPolygons)
            throw std::length_error("Initial brush exceeds workspace capacity");
        vertices.resize(static_cast<std::size_t>(limits.maxBrushVertices));
        polygons.resize(static_cast<std::size_t>(limits.maxBrushPolygons));
        edges.resize(static_cast<std::size_t>(limits.maxBrushEdges)); links.resize(edges.size());
        std::copy_n(source.vertices,source.vertexCount,vertices.data());
        lower=upper=vertices[0];
        planes.reserve(static_cast<std::size_t>(source.surfaceCount));
        for (int s=0;s<source.surfaceCount;++s) {
            const auto p=source.surfaces[s].plane; const auto n=p.normal;
            const double square=(double(n.x)*n.x+double(n.y)*n.y)+double(n.z)*n.z;
            if (!finite(n)||!std::isfinite(p.distance)||std::abs(square-1)>1e-4) throw std::invalid_argument("Source planes must be finite and unit");
            planes.push_back(p);
        }
        for (int v=0;v<source.vertexCount;++v) {
            if (!finite(vertices[v])) throw std::invalid_argument("Nonfinite source position");
            const auto p=vertices[v];
            lower={std::min(lower.x,p.x),std::min(lower.y,p.y),std::min(lower.z,p.z)};
            upper={std::max(upper.x,p.x),std::max(upper.y,p.y),std::max(upper.z,p.z)};
            for (const auto& plane:planes) if (distance(plane,vertices[v])>kPlaneDistanceTolerance)
                throw std::invalid_argument("Source brush is not inside its convex planes");
        }
        std::vector<unsigned char> owned(static_cast<std::size_t>(source.edgeCount),0);
        for (int p=0;p<source.polygonCount;++p) {
            const auto polygon=source.polygons[p];
            if (polygon.edgeCount<3 || polygon.firstEdge<0 || polygon.firstEdge>source.edgeCount-polygon.edgeCount
                || polygon.surfaceIndex<0 || polygon.surfaceIndex>=source.surfaceCount)
                throw std::invalid_argument("Invalid source polygon span/surface");
            polygons[p]={polygon.edgeCount,polygon.firstEdge,polygon.surfaceIndex,0,0,0};
            for (int c=0;c<polygon.edgeCount;++c) {
                const int e=polygon.firstEdge+c; const auto half=source.edges[e];
                if (owned[e]++ || half.vertexIndex<0 || half.vertexIndex>=source.vertexCount || half.twinIndex<0
                    || half.twinIndex>=source.edgeCount || half.twinIndex==e || source.edges[half.twinIndex].twinIndex!=e)
                    throw std::invalid_argument("Invalid source halfedge/twin");
                if (std::abs(distance(planes[polygon.surfaceIndex],vertices[half.vertexIndex]))>kPlaneDistanceTolerance)
                    throw std::invalid_argument("Source polygon is off its surface plane");
                edges[e]={polygon.firstEdge+(c+1)%polygon.edgeCount,half.vertexIndex,half.twinIndex,p};
                links[e]={polygon.firstEdge+(c+polygon.edgeCount-1)%polygon.edgeCount,-1};
            }
        }
        for (int e=0;e<source.edgeCount;++e) {
            if (!owned[e]) throw std::invalid_argument("Source halfedge has no polygon");
            const int twin=edges[e].twinEdge;
            if (edges[e].vertexIndex!=edges[links[twin].previousEdge].vertexIndex
                || edges[links[e].previousEdge].vertexIndex!=edges[twin].vertexIndex)
                throw std::invalid_argument("Source twin endpoints differ");
        }
        for (int p=0;p<source.polygonCount;++p) {
            const auto& polygon=polygons[p]; const auto n=planes[polygon.surfaceIndex].normal;
            double area=0;
            for (int c=0;c<polygon.edgeCount;++c) {
                const auto a=vertices[edges[polygon.firstEdge+c].vertexIndex];
                const auto b=vertices[edges[polygon.firstEdge+(c+1)%polygon.edgeCount].vertexIndex];
                area+=(double(a.y)*b.z-double(a.z)*b.y)*n.x+(double(a.z)*b.x-double(a.x)*b.z)*n.y+(double(a.x)*b.y-double(a.y)*b.x)*n.z;
            }
            if (!(area>0)) throw std::invalid_argument("Source polygon winding/area is invalid");
        }
        surfaces.planes=planes.data();
        memory={polygons.data(),edges.data(),links.data(),vertices.data(),source.polygonCount,source.edgeCount,source.vertexCount,
            limits.maxBrushPolygons,limits.maxBrushEdges/4,limits.maxBrushVertices};
    }
};

// A separating clipper plane makes every subject fragment Outside. Resolve
// that constant before building the decision diagram, rather than compiling
// a dependency on every brush and rediscovering it for each polygon. Require
// the same non-coplanar relation as clipFragment's early rejection. The error
// margin covers float dot/subtract rounding at the current coordinate scale.
bool whollyOutside(const BrushScratch& subject,const BrushScratch& clipper) {
    const auto lo=subject.lower,hi=subject.upper;
    for (const auto& plane:clipper.planes) {
        const auto n=plane.normal;
        const Vector3 nearest{n.x>=0?lo.x:hi.x,n.y>=0?lo.y:hi.y,n.z>=0?lo.z:hi.z};
        const double magnitude=std::abs(double(n.x))*std::max(std::abs(lo.x),std::abs(hi.x))
            +std::abs(double(n.y))*std::max(std::abs(lo.y),std::abs(hi.y))
            +std::abs(double(n.z))*std::max(std::abs(lo.z),std::abs(hi.z))+std::abs(plane.distance);
        const double margin=kPlaneDistanceTolerance+1e-4+8*std::numeric_limits<float>::epsilon()*magnitude;
        if (distance(plane,nearest)<=margin) continue;
        bool separate=true;
        for (const auto& source:subject.planes)
            if (coplanarRelation(source,plane)!=PlaneRelation::Separate) { separate=false; break; }
        if (separate) return true;
    }
    return false;
}
void resetProgramCache(const SceneBuildInput& input,ConvexPreparationCache& cache) {
    std::vector<std::byte> key;
    auto append=[&](const void* data,std::size_t bytes) {
        if (!bytes) return;
        const auto begin=static_cast<const std::byte*>(data);
        key.insert(key.end(),begin,begin+bytes);
    };
    append(&input.rootNode,sizeof(input.rootNode));
    append(&input.nodeCount,sizeof(input.nodeCount));
    append(input.nodes,std::size_t(input.nodeCount)*sizeof(*input.nodes));
    append(&input.childCount,sizeof(input.childCount));
    append(input.children,std::size_t(input.childCount)*sizeof(*input.children));
    if (cache.programTreeKey!=key) {
        cache.programs.clear();
        cache.programBytes=0;
        cache.programTreeKey=std::move(key);
    }
    cache.programHits=cache.programMisses=0;
}
CategorizationProgram sceneProgram(const SceneBuildInput& input,int target,
    std::vector<std::uint8_t> hints,ConvexPreparationCache* cache) {
    if (cache) {
        const auto found=cache->programs.find(target);
        if (found!=cache->programs.end() && found->second.hints==hints) {
            ++cache->programHits;
            return found->second.result;
        }
        ++cache->programMisses;
    }
    auto result=compileCategorization(input.nodes,input.nodeCount,input.children,input.childCount,
        target,hints.data(),input.rootNode);
    if (cache) {
        auto found=cache->programs.find(target);
        if (found!=cache->programs.end()) {
            cache->programBytes-=found->second.bytes;
            cache->programs.erase(found);
        }
        const auto bytes=hints.size()+result.rows.size()*sizeof(CategoryTransition);
        if (bytes<=cache->programBudget) {
            if (bytes>cache->programBudget-cache->programBytes) {
                cache->programs.clear();cache->programBytes=0;
            }
            cache->programs.emplace(target,ConvexPreparationCache::ProgramEntry{std::move(hints),result,bytes});
            cache->programBytes+=bytes;
        }
    }
    return result;
}

std::vector<std::byte> fragmentKey(const SceneBrushInput& source,const CategorizationProgram& program,
    const std::vector<ConvexBrushView>& clippers) {
    std::vector<std::byte> key;
    auto append=[&](const auto* data,std::size_t count) {
        if (!count) return;
        const auto begin=reinterpret_cast<const std::byte*>(data);
        key.insert(key.end(),begin,begin+count*sizeof(*data));
    };
    const int sizes[]={source.vertexCount,source.edgeCount,source.polygonCount,source.surfaceCount};
    append(sizes,4);append(source.vertices,source.vertexCount);append(source.edges,source.edgeCount);
    append(source.polygons,source.polygonCount);
    for (int p=0;p<source.surfaceCount;++p) append(&source.surfaces[p].plane,1);
    append(&program.initialState,1);
    const std::size_t rows=program.rows.size();append(&rows,1);append(program.rows.data(),rows);
    int previous=-1;
    for (const auto& row:program.rows) {
        if (row.brushIndex==previous) continue;
        previous=row.brushIndex;
        const auto& clipper=clippers.at(static_cast<std::size_t>(previous));
        append(&clipper.planeCount,1);append(clipper.planes,clipper.planeCount);
    }
    return key;
}
void rememberFragments(ConvexPreparationCache& cache,int id,std::vector<std::byte> key,const BrushMemoryView& mesh) {
    const auto size=key.capacity()+std::size_t(mesh.polygonCount)*sizeof(PolygonRecord)
        +std::size_t(mesh.edgeCount)*(sizeof(HalfEdgeRecord)+sizeof(EdgeLinkRecord))
        +std::size_t(mesh.vertexCount)*sizeof(Vector3);
    auto old=cache.fragments.find(id);
    if (old!=cache.fragments.end()) { cache.fragmentBytes-=old->second.bytes;cache.fragments.erase(old); }
    if (size>cache.fragmentBudget) return;
    if (size>cache.fragmentBudget-cache.fragmentBytes) { cache.fragments.clear();cache.fragmentBytes=0; }
    ConvexPreparationCache::FragmentEntry entry;
    entry.key=std::move(key);
    entry.polygons.assign(mesh.polygons,mesh.polygons+mesh.polygonCount);
    entry.edges.assign(mesh.edges,mesh.edges+mesh.edgeCount);
    entry.links.assign(mesh.edgeLinks,mesh.edgeLinks+mesh.edgeCount);
    entry.vertices.assign(mesh.vertices,mesh.vertices+mesh.vertexCount);
    entry.bytes=entry.key.capacity()+entry.polygons.capacity()*sizeof(PolygonRecord)
        +entry.edges.capacity()*sizeof(HalfEdgeRecord)+entry.links.capacity()*sizeof(EdgeLinkRecord)
        +entry.vertices.capacity()*sizeof(Vector3);
    if (entry.bytes>cache.fragmentBudget) return;
    if (entry.bytes>cache.fragmentBudget-cache.fragmentBytes) { cache.fragments.clear();cache.fragmentBytes=0; }
    cache.fragmentBytes+=entry.bytes;cache.fragments.emplace(id,std::move(entry));
}

}
ExportedScene buildConvexScene(const SceneBuildInput& input) { return buildConvexScene(input,nullptr); }
static ExportedScene buildScene(const SceneBuildInput& input,ConvexPreparationCache* cache,
    std::uint64_t scratchBudget) {
    if (input.abiVersion!=kSceneAbiVersion || input.nodeCount<=0 || !input.nodes || input.childCount<0
        || (input.childCount&&!input.children) || input.brushCount<=0 || !input.brushes || input.maxGapSplitsPerBrush<0
        || input.maxBrushVertices<=0 || input.maxBrushEdges<=0 || input.maxBrushEdges%4 || input.maxBrushPolygons<=0)
        throw std::invalid_argument("Invalid scene build/version/workspace");
    const bool profiling=std::getenv("OPENCSG_PROFILE")!=nullptr;
    auto phaseStart=std::chrono::steady_clock::now();
    auto phase=[&](const char* name) {
        if(!profiling)return;
        const auto now=std::chrono::steady_clock::now();
        std::clog<<"OPENCSG_PROFILE "<<name<<" "<<std::chrono::duration<double,std::milli>(now-phaseStart).count()<<" ms\n";
        phaseStart=now;
    };
    std::vector<int> nodeToBrush(static_cast<std::size_t>(input.nodeCount),-1); std::set<int> ids;
    std::vector<CategorizationProgram> programs; programs.reserve(static_cast<std::size_t>(input.brushCount));
    for (int b=0;b<input.brushCount;++b) {
        const auto& brush=input.brushes[b];
        if (brush.nodeIndex<0 || brush.nodeIndex>=input.nodeCount || !input.nodes[brush.nodeIndex].isBrush
            || nodeToBrush[brush.nodeIndex]!=-1 || brush.brushIndex<0 || !ids.insert(brush.brushIndex).second)
            throw std::invalid_argument("Invalid scene brush/node IDs");
        nodeToBrush[brush.nodeIndex]=b;
    }
    for (int n=0;n<input.nodeCount;++n) if (input.nodes[n].isBrush && nodeToBrush[n]<0)
        throw std::invalid_argument("Tree brush has no source mesh");
    std::vector<std::unique_ptr<BrushScratch>> owned; owned.reserve(static_cast<std::size_t>(input.brushCount));
    std::vector<ConvexBrushView> clippers(static_cast<std::size_t>(input.nodeCount),{nullptr,0});
    std::vector<SceneBuildInput> limits(static_cast<std::size_t>(input.brushCount),input);
    auto bytes=[](const SceneBuildInput& limit) {
        return std::uint64_t(limit.maxBrushVertices)*sizeof(Vector3)
            +std::uint64_t(limit.maxBrushPolygons)*sizeof(PolygonRecord)
            +std::uint64_t(limit.maxBrushEdges)*(sizeof(HalfEdgeRecord)+sizeof(EdgeLinkRecord));
    };
    std::uint64_t reserved=0;
    auto allocate=[&](int b,const SceneBuildInput& limit) {
        const auto old=owned[b] ? bytes(limits[b]):0;
        const auto next=bytes(limit);
        if (scratchBudget && (next>scratchBudget || reserved-old>scratchBudget-next))
            throw std::length_error("CSG clipping workspace exceeds the "
                +std::to_string(scratchBudget/(1024*1024))+" MiB scratch budget for "
                +std::to_string(input.brushCount)+" brushes");
        // Free the old scratch first: the budget also applies during retries.
        owned[b].reset();
        owned[b]=std::make_unique<BrushScratch>(input.brushes[b],limit);
        reserved=reserved-old+next;limits[b]=limit;
        clippers[input.brushes[b].nodeIndex]={owned[b]->planes.data(),static_cast<int>(owned[b]->planes.size())};
    };
    owned.resize(static_cast<std::size_t>(input.brushCount));
    for (int b=0;b<input.brushCount;++b) {
        auto limit=input;
        if (scratchBudget) {
            const auto& source=input.brushes[b];
            limit.maxBrushVertices=static_cast<int>(std::min<std::int64_t>(input.maxBrushVertices,std::int64_t(source.vertexCount)+512));
            limit.maxBrushEdges=static_cast<int>(std::min<std::int64_t>(input.maxBrushEdges,(std::int64_t(source.edgeCount)+4099)&~std::int64_t(3)));
            limit.maxBrushPolygons=static_cast<int>(std::min<std::int64_t>(input.maxBrushPolygons,std::int64_t(source.polygonCount)+512));
        }
        allocate(b,limit);
    }
    phase("scratch");
    if (cache) {
        resetProgramCache(input,*cache);
        cache->fragmentHits=cache->fragmentMisses=0;
        for (auto it=cache->fragments.begin();it!=cache->fragments.end();) {
            if (!ids.count(it->first)) { cache->fragmentBytes-=it->second.bytes;it=cache->fragments.erase(it); }
            else ++it;
        }
    }
    for (int b=0;b<input.brushCount;++b) {
        std::vector<std::uint8_t> hints(static_cast<std::size_t>(input.nodeCount),1);
        for (int c=0;c<input.brushCount;++c)
            if (c!=b && whollyOutside(*owned[b],*owned[c])) hints[input.brushes[c].nodeIndex]=0;
        // Resolve leaves, never remove a branch: an empty intersection still
        // changes the result, including nested additive/subtractive groups.
        programs.push_back(sceneProgram(input,input.brushes[b].nodeIndex,std::move(hints),cache));
    }
    phase("programs");
    if (profiling && cache)
        std::clog<<"OPENCSG_PROFILE program-cache hits="<<cache->programHits
            <<" misses="<<cache->programMisses<<" bytes="<<cache->programBytes<<"\n";
    std::vector<CategorizedBrushView> categorized;
    for (int b=0;b<input.brushCount;++b) {
        std::vector<std::byte> key;
        bool reused=false;
        if (cache) {
            key=fragmentKey(input.brushes[b],programs[b],clippers);
            const auto found=cache->fragments.find(input.brushes[b].brushIndex);
            if (found!=cache->fragments.end() && found->second.key==key) {
                const auto& entry=found->second;
                auto limit=limits[b];
                const auto vertices=entry.vertices.size(),edges=(entry.edges.size()+3)&~std::size_t(3),polygons=entry.polygons.size();
                if (vertices<=std::size_t(input.maxBrushVertices) && edges<=std::size_t(input.maxBrushEdges)
                    && polygons<=std::size_t(input.maxBrushPolygons) && (scratchBudget ||
                    (vertices<=std::size_t(limit.maxBrushVertices) && edges<=std::size_t(limit.maxBrushEdges)
                        && polygons<=std::size_t(limit.maxBrushPolygons)))) {
                    if (vertices>std::size_t(limit.maxBrushVertices) || edges>std::size_t(limit.maxBrushEdges)
                        || polygons>std::size_t(limit.maxBrushPolygons)) {
                        limit.maxBrushVertices=std::max(limit.maxBrushVertices,static_cast<int>(vertices));
                        limit.maxBrushEdges=std::max(limit.maxBrushEdges,static_cast<int>(edges));
                        limit.maxBrushPolygons=std::max(limit.maxBrushPolygons,static_cast<int>(polygons));
                        allocate(b,limit);
                    }
                    auto& mesh=owned[b]->memory;
                    std::copy(entry.polygons.begin(),entry.polygons.end(),mesh.polygons);
                    std::copy(entry.edges.begin(),entry.edges.end(),mesh.edges);
                    std::copy(entry.links.begin(),entry.links.end(),mesh.edgeLinks);
                    std::copy(entry.vertices.begin(),entry.vertices.end(),mesh.vertices);
                    mesh.polygonCount=static_cast<int>(polygons);mesh.edgeCount=static_cast<int>(entry.edges.size());
                    mesh.vertexCount=static_cast<int>(vertices);reused=true;++cache->fragmentHits;
                }
            }
            if (!reused) ++cache->fragmentMisses;
        }
        for (;!reused;) {
            try {
                auto& current=*owned[b];
                categorizeConvexFragments(current.memory,current.surfaces,input.brushes[b].surfaceCount,programs[b],clippers.data(),input.nodeCount);
                break;
            } catch (const std::length_error& error) {
                if (!scratchBudget) throw;
                auto limit=limits[b];
                const std::string reason=error.what();
                int* capacity=nullptr;int maximum=0;
                if (reason=="Preallocated vertices exhausted") { capacity=&limit.maxBrushVertices;maximum=input.maxBrushVertices; }
                else if (reason=="Preallocated edge chunks exhausted") { capacity=&limit.maxBrushEdges;maximum=input.maxBrushEdges; }
                else if (reason=="Preallocated polygons exhausted") { capacity=&limit.maxBrushPolygons;maximum=input.maxBrushPolygons; }
                else throw;
                if (*capacity>=maximum)
                    throw std::length_error("CSG clipping workspace reached its index limit: "+reason);
                *capacity=static_cast<int>(std::min<std::int64_t>(maximum,std::int64_t(*capacity)*2));
                // A split may have partially modified this brush. Retry it from
                // immutable source data; all other brushes keep their workspace.
                allocate(b,limit);
            }
        }
        if (cache && !reused) rememberFragments(*cache,input.brushes[b].brushIndex,std::move(key),owned[b]->memory);
        categorized.push_back({&owned[b]->memory,&owned[b]->surfaces});
    }
    phase("categorize");
    if (profiling && cache)
        std::clog<<"OPENCSG_PROFILE fragment-cache hits="<<cache->fragmentHits
            <<" misses="<<cache->fragmentMisses<<" bytes="<<cache->fragmentBytes<<"\n";
    removeOppositeCoincidentFragments(categorized.data(),input.brushCount);
    phase("opposite");
    std::vector<ConvexMeshInput> prepareInputs;
    for (int b=0;b<input.brushCount;++b) prepareInputs.push_back({&owned[b]->memory,&owned[b]->surfaces,input.brushes[b].surfaceCount,input.brushes[b].brushIndex});
    const auto prepared=prepareConvexMeshes(prepareInputs.data(),input.brushCount,cache);
    phase("prepare");
    if (profiling && cache)
        std::clog<<"OPENCSG_PROFILE prepare-cache hits="<<cache->hits
            <<" misses="<<cache->misses<<" optimization-hits="<<cache->optimizationHits<<"\n";
    std::vector<ConvexGapInput> gapInputs;
    for (int b=0;b<input.brushCount;++b) gapInputs.push_back({&prepared[b],&owned[b]->surfaces,input.brushes[b].surfaceCount});
    const auto repaired=repairConvexGaps(gapInputs.data(),input.brushCount,input.maxGapSplitsPerBrush,cache);
    phase("gaps");
    if (profiling && cache) std::clog<<"OPENCSG_PROFILE gap-cache hits="<<cache->gapHits
        <<" misses="<<cache->gapMisses<<" brushes="<<cache->gapReusedBrushes<<" bytes="<<cache->gapBytes<<"\n";
    std::vector<SceneExportInput> exportInputs;
    for (int b=0;b<input.brushCount;++b) exportInputs.push_back({&repaired.brushes[b],input.brushes[b].surfaces,input.brushes[b].surfaceCount});
    auto result=exportPreparedScene(exportInputs.data(),input.brushCount);
    phase("export");
    return result;
}
ExportedScene buildConvexScene(const SceneBuildInput& input,ConvexPreparationCache* cache) {
    return buildScene(input,cache,0);
}
ExportedScene buildConvexSceneAdaptive(const SceneBuildInput& input,ConvexPreparationCache* cache,
    std::uint64_t scratchBudget) {
    if (!scratchBudget) throw std::invalid_argument("Adaptive workspace needs a positive budget");
    return buildScene(input,cache,scratchBudget);
}

}
