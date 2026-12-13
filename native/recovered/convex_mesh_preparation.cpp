#include "realtimecsg/recovered_convex_csg.h"
#include "realtimecsg/recovered_mesh_optimization.h"
#include <algorithm>
#include <cmath>
#include <limits>
#include <set>
#include <stdexcept>
#include <utility>
#include <cstring>

namespace realtimecsg::recovered {
namespace {
int bounded(std::uint64_t n) {
    if (n>static_cast<std::uint64_t>(std::numeric_limits<int>::max()))
        throw std::length_error("Convex preparation exceeds index limits");
    return static_cast<int>(n);
}
template<class T> std::vector<T> copy(const T* data, int count) {
    if (count<0 || (count && !data)) throw std::invalid_argument("Missing convex preparation buffer");
    if (!count) return {};
    return {data,data+count};
}
BrushEdgeBounds bounds(const BrushMemoryView& mesh) {
    if (mesh.vertexCount<=0 || !mesh.vertices) throw std::invalid_argument("Convex source has no vertices");
    auto p=mesh.vertices[0]; BrushEdgeBounds b{p.x,p.x,p.y,p.y,p.z,p.z};
    for (int v=0;v<mesh.vertexCount;++v) {
        p=mesh.vertices[v];
        if (!std::isfinite(p.x) || !std::isfinite(p.y) || !std::isfinite(p.z))
            throw std::invalid_argument("Nonfinite convex source vertex");
        b.minX=std::min(b.minX,p.x); b.maxX=std::max(b.maxX,p.x);
        b.minY=std::min(b.minY,p.y); b.maxY=std::max(b.maxY,p.y);
        b.minZ=std::min(b.minZ,p.z); b.maxZ=std::max(b.maxZ,p.z);
    }
    return b;
}
struct ContextStorage {
    std::vector<std::uint32_t> boundary;
    std::vector<int> removed,incident,removedVertices,polygon;
    std::vector<Vector3> normals;
    PlaneOptimizationContextView view;
    ContextStorage(int tc, int vc):boundary(tc),removed(tc),incident(tc),removedVertices(vc),polygon(vc),normals(vc),
        view{{boundary.data(),0,tc},{removed.data(),0,tc},{incident.data(),0,tc},
             {removedVertices.data(),0,vc},{polygon.data(),0,vc},{normals.data(),0,vc}} {}
};
bool nearby(const BrushEdgeBounds& a,const BrushEdgeBounds& b) {
    // FindBrushEdges accepts endpoints within 1e-4 of the foreign bounds.
    // Keep contacts and near contacts; exclude only pairs that cannot supply
    // even one accepted endpoint. Use double differences to avoid rounding in
    // the broad phase being stricter than the recovered float predicate.
    constexpr double margin=1.0000001e-4;
    return !(double(a.minX)-b.maxX>margin || double(b.minX)-a.maxX>margin
        || double(a.minY)-b.maxY>margin || double(b.minY)-a.maxY>margin
        || double(a.minZ)-b.maxZ>margin || double(b.minZ)-a.maxZ>margin);
}
PreparedConvexBrush prepare(const ConvexMeshInput* inputs, int index,
                           const std::vector<BrushEdgeBounds>& boxes,const std::vector<int>& neighbors,
                           int foreignPlaneCapacity,ConvexPreparationCache* cache,
                           std::vector<std::byte>& optimizationKey) {
    const auto& input=inputs[index]; const auto& source=*input.brush;
    auto polygons=copy(source.polygons,source.polygonCount);
    auto edges=copy(source.edges,source.edgeCount);
    auto links=copy(source.edgeLinks,source.edgeCount);
    auto vertices=copy(source.vertices,source.vertexCount);
    auto brush=source;
    brush.polygons=polygons.data(); brush.edges=edges.data(); brush.edgeLinks=links.data(); brush.vertices=vertices.data();
    // Every preparation starts a fresh group namespace. Historical or stale
    // input tags must never masquerade as valid IDs in the new group vectors.
    for (auto& link:links) link.unidentified_04=-1;
    std::vector<std::vector<BrushTriangleEdge>> refs(static_cast<std::size_t>(source.edgeCount));
    std::vector<BrushEdgeGroupView> groups(refs.size());
    const BrushSpaceTransform identity{{1,0,0,0,0,1,0,0,0,0,1,0,0,0,0,1}};
    auto checkedVertex=[&](int index) {
        if(index<0 || index>=brush.vertexCount) throw std::invalid_argument("Invalid preparation vertex");
        return vertices[index];
    };
    int groupCount=0;
    for (int p=0;p<brush.polygonCount;++p) {
        const int surface=polygons[p].surfaceIndex;
        const auto& polygon=polygons[p];
        if (polygon.edgeCount==0) continue;
        int edge=polygon.firstEdge;
        if (edge<0 || edge>=brush.edgeCount) throw std::invalid_argument("Invalid preparation polygon edge");
        const auto first=checkedVertex(edges[edge].vertexIndex);
        BrushEdgeBounds polygonBounds{first.x,first.x,first.y,first.y,first.z,first.z};
        for (int c=0;c<polygon.edgeCount;++c) {
            if (edge<0 || edge>=brush.edgeCount) throw std::invalid_argument("Invalid preparation polygon loop");
            const auto v=checkedVertex(edges[edge].vertexIndex);
            polygonBounds.minX=std::min(polygonBounds.minX,v.x); polygonBounds.maxX=std::max(polygonBounds.maxX,v.x);
            polygonBounds.minY=std::min(polygonBounds.minY,v.y); polygonBounds.maxY=std::max(polygonBounds.maxY,v.y);
            polygonBounds.minZ=std::min(polygonBounds.minZ,v.z); polygonBounds.maxZ=std::max(polygonBounds.maxZ,v.z);
            edge=edges[edge].nextEdge;
        }
        for (const int b:neighbors) {
            if (!nearby(polygonBounds,boxes[b])) continue;
            for (int f=0;f<inputs[b].planeCount;++f) {
                // One call can create at most one group per polygon edge.
                // Reuse unused slots; do not allocate refs for every scratch
                // edge before knowing whether it can ever supply a group.
                const int slots=std::min(polygon.edgeCount,source.edgeCount-groupCount);
                for (int g=groupCount;g<groupCount+slots;++g) if (refs[g].empty()) {
                    refs[g].resize(static_cast<std::size_t>(foreignPlaneCapacity));
                    groups[g]={refs[g].data(),0,foreignPlaneCapacity,0,0,{}};
                }
                findBrushEdges(brush,p,input.surfaces->planes[surface],inputs[b].surfaces->planes,inputs[b].planeCount,
                    boxes[b],identity,inputs[b].brushIndex,f,groups.data(),groupCount,source.edgeCount);
            }
        }
    }
    groups.resize(static_cast<std::size_t>(groupCount));
    // Merges can append all other groups' refs into one root. Reserving the
    // total actual ref count bounds that storage without speculative retries.
    std::size_t totalRefs=0;
    for (const auto& group:groups) totalRefs+=static_cast<std::size_t>(group.surfaceRefCount);
    const int refCapacity=bounded(totalRefs);
    for (int g=0;g<groupCount;++g) {
        refs[g].resize(static_cast<std::size_t>(std::max(refCapacity,1)));
        groups[g].surfaceRefs=refs[g].data(); groups[g].surfaceRefCapacity=refCapacity;
    }
    if (cache) {
        // Neighbor bounds/planes may change without changing any discovered
        // source group. Compare the exact inputs of Create/Optimize after
        // discovery before repeating those expensive passes.
        auto append=[&](const auto* data,std::size_t count) {
            if (!count) return;
            const auto old=optimizationKey.size();optimizationKey.resize(old+count*sizeof(*data));
            std::memcpy(optimizationKey.data()+old,data,count*sizeof(*data));
        };
        const int sizes[]={brush.polygonCount,brush.edgeCount,brush.vertexCount,input.planeCount,groupCount};
        append(sizes,5);append(polygons.data(),polygons.size());append(edges.data(),edges.size());
        append(links.data(),links.size());append(vertices.data(),vertices.size());
        append(input.surfaces->planes,input.planeCount);
        for(const auto& group:groups) {
            const int descriptor[]={group.surfaceRefCount,group.surfaceA,group.surfaceB};
            append(descriptor,3);append(&group.line,1);append(group.surfaceRefs,group.surfaceRefCount);
        }
        const auto previous=cache->entries.find(input.brushIndex);
        if(previous!=cache->entries.end() && previous->second.optimizationKey==optimizationKey) {
            ++cache->optimizationHits;
            return previous->second.result;
        }
    }
    auto mesh=triangulateConvexBrush(brush,*input.surfaces,input.planeCount);
    const int initialTC=bounded(mesh.triangles.size()), initialVC=bounded(mesh.vertices.size());
    // At most one Split per original vertex in the second pass. Removed slots
    // are retained until that pass's compaction; account for all temporaries.
    const int tc=bounded(std::uint64_t(initialTC)+2ull*initialVC+2);
    const int vc=bounded(2ull*initialVC+1);
    if (tc>=(1<<30)) throw std::length_error("Convex preparation triangle handles overflow");
    mesh.triangles.resize(static_cast<std::size_t>(tc)); mesh.vertices.resize(static_cast<std::size_t>(vc));
    for (auto& triangle:mesh.triangles) for (auto& link:triangle.brushEdges) link={-1,kInvalidTriangleEdge};
    TriangleMeshView view{mesh.triangles.data(),mesh.vertices.data(),nullptr,nullptr,initialTC,initialVC,tc,vc};
    std::vector<std::vector<std::uint32_t>> handles(static_cast<std::size_t>(groupCount));
    std::vector<BrushEdgeTriangleList> sources(static_cast<std::size_t>(groupCount));
    std::vector<BrushEdgeConnectionList> connections(static_cast<std::size_t>(groupCount));
    const int sourceCapacity=bounded(std::uint64_t(tc)*3);
    for (int g=0;g<groupCount;++g) {
        handles[g].resize(static_cast<std::size_t>(sourceCapacity)); sources[g]={handles[g].data(),0,sourceCapacity};
    }
    ContextStorage context(tc,vc);
    optimizeTriangleMesh(view,*input.surfaces,input.planeCount,context.view,groups.data(),sources.data(),connections.data(),groupCount);
    cleanUpBrushEdges(view,groups.data(),sources.data(),connections.data(),groupCount);
    mesh.triangles.resize(static_cast<std::size_t>(view.triangleCount)); mesh.vertices.resize(static_cast<std::size_t>(view.vertexCount));
    PreparedConvexBrush result{input.brushIndex,std::move(mesh),{}};
    result.edgeGroups.reserve(static_cast<std::size_t>(groupCount));
    for (int g=0;g<groupCount;++g) {
        const auto& group=groups[g]; const auto& list=sources[g];
        result.edgeGroups.push_back({copy(group.surfaceRefs,group.surfaceRefCount),copy(list.edges,list.count),
            group.surfaceA,group.surfaceB,group.line,{}});
    }
    return result;
}
}
std::vector<PreparedConvexBrush> prepareConvexMeshes(const ConvexMeshInput* inputs,int count) {
    return prepareConvexMeshes(inputs,count,nullptr);
}
std::vector<PreparedConvexBrush> prepareConvexMeshes(const ConvexMeshInput* inputs,int count,ConvexPreparationCache* cache) {
    if (count<0 || (count && !inputs)) throw std::invalid_argument("Invalid convex preparation inputs");
    std::set<int> ids;
    std::vector<BrushEdgeBounds> boxes; boxes.reserve(static_cast<std::size_t>(count));
    for (int b=0;b<count;++b) {
        const auto& in=inputs[b];
        if (!in.brush || !in.surfaces || !in.surfaces->planes || in.planeCount<=0 || in.brushIndex<0
            || !ids.insert(in.brushIndex).second) throw std::invalid_argument("Invalid convex preparation brush");
        const auto& m=*in.brush;
        if (m.polygonCount<=0 || m.polygonCount>m.polygonCapacity || !m.polygons
            || m.edgeCount<0 || std::int64_t(m.edgeCount)>std::int64_t(m.edgeChunkCapacity)*4
            || (m.edgeCount && (!m.edges || !m.edgeLinks))
            || m.vertexCount<0 || m.vertexCount>m.vertexCapacity)
            throw std::invalid_argument("Invalid convex preparation mesh sizes");
        for (int p=0;p<m.polygonCount;++p) if (m.polygons[p].surfaceIndex<0 || m.polygons[p].surfaceIndex>=in.planeCount
            || m.polygons[p].categorizationState<1 || m.polygons[p].categorizationState>3)
            throw std::invalid_argument("Convex preparation requires resolved source surfaces");
        for (int p=0;p<in.planeCount;++p) {
            const auto& plane=in.surfaces->planes[p]; const auto n=plane.normal;
            const float square=(n.x*n.x+n.y*n.y)+n.z*n.z;
            if (!std::isfinite(square) || !std::isfinite(plane.distance) || std::abs(square-1.f)>1e-4f)
                throw std::invalid_argument("Convex preparation requires finite unit planes");
        }
        boxes.push_back(bounds(m));
    }
    if(cache) {
        cache->hits=cache->misses=cache->optimizationHits=0;
        for(auto it=cache->entries.begin();it!=cache->entries.end();) {
            if(!ids.count(it->first)) { cache->bytes-=it->second.bytes; it=cache->entries.erase(it); }
            else ++it;
        }
    }
    std::vector<PreparedConvexBrush> result; result.reserve(static_cast<std::size_t>(count));
    for (int b=0;b<count;++b) {
        std::vector<int> neighbors;
        std::uint64_t planes=0;
        for (int c=0;c<count;++c) if (c!=b && nearby(boxes[b],boxes[c])) {
            neighbors.push_back(c); planes+=inputs[c].planeCount;
        }
        // Reference storage is bounded by possible neighbors, not the total
        // number of surfaces in the map, for every edge slot of every brush.
        std::vector<std::byte> key;
        if(cache) {
            auto append=[&](const auto* data,std::size_t size) {
                const auto old=key.size(); key.resize(old+size*sizeof(*data));
                if(size)std::memcpy(key.data()+old,data,size*sizeof(*data));
            };
            const auto& m=*inputs[b].brush;
            const int sizes[]={m.polygonCount,m.edgeCount,m.vertexCount,inputs[b].planeCount,inputs[b].brushIndex};
            append(sizes,5);append(m.polygons,m.polygonCount);append(m.edges,m.edgeCount);
            append(m.edgeLinks,m.edgeCount);append(m.vertices,m.vertexCount);
            append(inputs[b].surfaces->planes,inputs[b].planeCount);
            for(int n:neighbors) {
                const int descriptor[]={inputs[n].brushIndex,inputs[n].planeCount};
                append(descriptor,2);append(&boxes[n],1);append(inputs[n].surfaces->planes,inputs[n].planeCount);
            }
            auto it=cache->entries.find(inputs[b].brushIndex);
            if(it!=cache->entries.end() && it->second.key==key) {
                result.push_back(it->second.result);++cache->hits;continue;
            }
            ++cache->misses;
        }
        std::vector<std::byte> optimizationKey;
        result.push_back(prepare(inputs,b,boxes,neighbors,bounded(planes),cache,optimizationKey));
        if(cache) {
            const auto& value=result.back();
            std::size_t bytes=key.capacity()+optimizationKey.capacity()+value.mesh.triangles.size()*sizeof(TriangleRecord)
                +value.mesh.vertices.size()*sizeof(TriangleVertexRecord)+value.edgeGroups.size()*sizeof(PreparedBrushEdgeGroup);
            for(const auto& group:value.edgeGroups)bytes+=group.surfaceRefs.size()*sizeof(BrushTriangleEdge)
                +group.triangleEdges.size()*sizeof(std::uint32_t)+group.connections.size()*sizeof(BrushTriangleEdge);
            auto old=cache->entries.find(inputs[b].brushIndex);
            if(old!=cache->entries.end()){cache->bytes-=old->second.bytes;cache->entries.erase(old);}
            if(bytes<=cache->budget) {
                if(bytes>cache->budget-cache->bytes){cache->entries.clear();cache->bytes=0;}
                cache->entries.emplace(inputs[b].brushIndex,ConvexPreparationCache::Entry{std::move(key),value,bytes,std::move(optimizationKey)});
                cache->bytes+=bytes;
            }
        }
    }
    return result;
}
}
