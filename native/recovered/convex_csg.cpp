#include "realtimecsg/recovered_convex_csg.h"

#include <cmath>
#include <algorithm>
#include <stdexcept>

namespace realtimecsg::recovered {
namespace {
// Mach-O Categorize: normal comparison at 0x3c574, distance at 0x3c564.
constexpr float normalToleranceSquared = 1.0000000116860974e-7f;
constexpr float distanceTolerance = 4.999999873689376e-6f;
bool closePlane(float x, float y, float z, float distance) {
    return ((x*x + y*y) + z*z) < normalToleranceSquared
        && std::abs(distance) < distanceTolerance;
}

CategoryIndex clipFragment(BrushMemoryView& memory, const SurfaceView& surfaces,
                          int polygon, const ConvexBrushView& clipper,
                          std::uint16_t outsideState) {
    // Reject a whole fragment before splitting against earlier planes. Otherwise
    // a disjoint brush can create hundreds of temporary fragments, only for a
    // later plane to classify all of them as outside. Use the same coplanarity
    // and alignment rules as the clipping pass to retain its tolerances.
    const auto& sourcePlane = surfaces.planes[memory.polygons[polygon].surfaceIndex];
    for (int p = 0; p < clipper.planeCount; ++p) {
        const auto& plane = clipper.planes[p];
        if (coplanarRelation(sourcePlane, plane) == PlaneRelation::Separate
            && alignment(memory.view(), surfaces, polygon, plane) == PolygonSplitResult::CompletelyOutside)
            return CategoryIndex::Outside;
    }
    CategoryIndex category = CategoryIndex::Inside;
    for (int p = 0; p < clipper.planeCount; ++p) {
        const auto& plane = clipper.planes[p];
        const auto relation = coplanarRelation(surfaces.planes[memory.polygons[polygon].surfaceIndex], plane);
        if (relation != PlaneRelation::Separate) {
            category = relation == PlaneRelation::Aligned ? CategoryIndex::Aligned : CategoryIndex::RevAligned;
            continue;
        }
        const auto result = alignment(memory.view(), surfaces, polygon, plane);
        if (result == PolygonSplitResult::CompletelyOutside) return CategoryIndex::Outside;
        if (result == PolygonSplitResult::Split) {
            int outside = -1;
            const auto split = splitByPlane(memory, surfaces, polygon, plane, outside);
            if (split == PolygonSplitResult::CompletelyOutside) return CategoryIndex::Outside;
            if (split == PolygonSplitResult::Split) {
                memory.polygons[outside].categorizationState = outsideState;
            } else if (split != PolygonSplitResult::CompletelyInside) {
                throw std::runtime_error("Unsupported degenerate convex split");
            }
        } else if (result == PolygonSplitResult::PlaneAligned) {
            category = CategoryIndex::Aligned;
        } else if (result == PolygonSplitResult::PlaneOppositeAligned) {
            category = CategoryIndex::RevAligned;
        } else if (result != PolygonSplitResult::CompletelyInside) {
            throw std::runtime_error("Unsupported degenerate convex alignment");
        }
    }
    return category;
}

bool containsPoint(const BrushMemoryView& memory, int polygon, const Vector3& normal, const Vector3& point) {
    const auto& poly = memory.polygons[polygon];
    int edge = poly.firstEdge;
    for (int i = 0; i < poly.edgeCount; ++i) {
        const auto& a = memory.vertices[memory.edges[edge].vertexIndex];
        edge = memory.edges[edge].nextEdge;
        const auto& b = memory.vertices[memory.edges[edge].vertexIndex];
        // Double precision here belongs to new cleanup, not recovered float code.
        const double x = double(b.x)-a.x, y = double(b.y)-a.y, z = double(b.z)-a.z;
        const double px = double(point.x)-a.x, py = double(point.y)-a.y, pz = double(point.z)-a.z;
        const double length = std::sqrt(x*x+y*y+z*z);
        const double side = (y*pz-z*py)*normal.x + (z*px-x*pz)*normal.y + (x*py-y*px)*normal.z;
        if (side < -1e-6*length) return false;
    }
    return true;
}
bool containsPolygon(const CategorizedBrushView& outer, int a, const CategorizedBrushView& inner, int b) {
    const auto& poly = inner.memory->polygons[b];
    const auto& normal = outer.surfaces->planes[outer.memory->polygons[a].surfaceIndex].normal;
    int edge = poly.firstEdge;
    for (int i = 0; i < poly.edgeCount; ++i) {
        if (!containsPoint(*outer.memory, a, normal, inner.memory->vertices[inner.memory->edges[edge].vertexIndex]))
            return false;
        edge = inner.memory->edges[edge].nextEdge;
    }
    return true;
}
Plane orientedPlane(const CategorizedBrushView& brush, int p) {
    const auto& poly = brush.memory->polygons[p];
    auto plane = brush.surfaces->planes[poly.surfaceIndex];
    if (poly.categorizationState == 3) {
        plane.normal = {-plane.normal.x,-plane.normal.y,-plane.normal.z};
        plane.distance = -plane.distance;
    }
    return plane;
}
} // namespace

PlaneRelation coplanarRelation(const Plane& a, const Plane& b) {
    // Original checks opposite orientation first (0x20140..0x2034b).
    if (closePlane(a.normal.x+b.normal.x, a.normal.y+b.normal.y, a.normal.z+b.normal.z,
                   a.distance+b.distance)) return PlaneRelation::OppositeAligned;
    if (closePlane(a.normal.x-b.normal.x, a.normal.y-b.normal.y, a.normal.z-b.normal.z,
                   a.distance-b.distance)) return PlaneRelation::Aligned;
    return PlaneRelation::Separate;
}

void categorizeConvexFragments(BrushMemoryView& memory, const SurfaceView& surfaces, int sourcePlaneCount,
                              const CategorizationProgram& program, const ConvexBrushView* clippers,
                              int clipperCount) {
    if (!surfaces.planes || sourcePlaneCount <= 0 || clipperCount < 0
        || (!clippers && clipperCount != 0)) throw std::invalid_argument("Invalid convex plane views");
    for (int p = 0; p < memory.polygonCount; ++p)
        if (memory.polygons[p].surfaceIndex < 0 || memory.polygons[p].surfaceIndex >= sourcePlaneCount)
            throw std::invalid_argument("Invalid source surface index");
    for (const auto& row : program.rows)
        if (row.brushIndex < 0 || row.brushIndex >= clipperCount
            || !clippers[row.brushIndex].planes || clippers[row.brushIndex].planeCount <= 0)
            throw std::invalid_argument("Missing convex clipper for program dependency");

    for (int p = 0; p < memory.polygonCount; ++p)
        memory.polygons[p].categorizationState = program.initialState;
    std::size_t first = 0;
    while (first < program.rows.size()) {
        std::size_t end = first + 1;
        const int brush = program.rows[first].brushIndex;
        while (end < program.rows.size() && program.rows[end].brushIndex == brush) ++end;
        // New outside fragments already have this stage's successor. Do not run
        // them through this brush again. Twin-edge insertions preserve other faces.
        const int stagePolygonCount = memory.polygonCount;
        for (int p = 0; p < stagePolygonCount; ++p) {
            const auto state = memory.polygons[p].categorizationState;
            for (std::size_t r = first; r < end; ++r) {
                const auto& row = program.rows[r];
                if (row.state != state) continue;
                const auto category = clipFragment(memory, surfaces, p, clippers[brush], row.next[3]);
                memory.polygons[p].categorizationState = row.next[static_cast<unsigned>(category)];
                break;
            }
        }
        first = end;
    }
    for (int p = 0; p < memory.polygonCount; ++p)
        if (memory.polygons[p].categorizationState < 1 || memory.polygons[p].categorizationState > 3)
            throw std::runtime_error("Unresolved convex fragment state");
}

std::int32_t removeOppositeCoincidentFragments(const CategorizedBrushView* brushes, int count) {
    if (count < 0 || (!brushes && count != 0)) throw std::invalid_argument("Invalid categorized brush views");
    for (int b = 0; b < count; ++b)
        if (!brushes[b].memory || !brushes[b].surfaces || !brushes[b].surfaces->planes)
            throw std::invalid_argument("Missing categorized mesh or planes");
    struct Candidate { float distance;int brush,polygon; };
    std::vector<Candidate> byDistance;
    for (int b=0;b<count;++b) {
        for (int p=0;p<brushes[b].memory->polygonCount;++p) {
            if (brushes[b].memory->polygons[p].categorizationState==1) continue;
            const float distance=orientedPlane(brushes[b],p).distance;
            if (std::isfinite(distance)) byDistance.push_back({distance,b,p});
        }
    }
    std::sort(byDistance.begin(),byDistance.end(),[](const Candidate& a,const Candidate& b) {
        if (a.distance!=b.distance) return a.distance<b.distance;
        return a.brush<b.brush || (a.brush==b.brush && a.polygon<b.polygon);
    });
    std::vector<std::pair<int,int>> candidates;
    int removed = 0;
    for (int a = 0; a < count; ++a) {
        for (int p = 0; p < brushes[a].memory->polygonCount; ++p) {
            auto& first = brushes[a].memory->polygons[p];
            if (first.categorizationState == 1) continue;
            const auto plane=orientedPlane(brushes[a],p);
            // Query one scene-wide plane index instead of searching every
            // brush separately for every face. Keep the old (brush,polygon)
            // order: equal-footprint contact cleanup has stable tie breaking.
            const double center=-double(plane.distance),margin=double(distanceTolerance)*1.0001;
            const auto begin=std::lower_bound(byDistance.begin(),byDistance.end(),center-margin,
                [](const Candidate& item,double value){return double(item.distance)<value;});
            const auto end=std::upper_bound(begin,byDistance.end(),center+margin,
                [](double value,const Candidate& item){return value<double(item.distance);});
            candidates.clear();
            for (auto it=begin;it!=end;++it) if (it->brush>a)
                candidates.push_back({it->brush,it->polygon});
            if (begin!=end && begin->distance!=(end-1)->distance)
                std::sort(candidates.begin(),candidates.end());
            for (const auto& candidate:candidates) {
                const int b=candidate.first,q=candidate.second;
                auto& second=brushes[b].memory->polygons[q];
                if (second.categorizationState==1) continue;
                if (coplanarRelation(plane,orientedPlane(brushes[b],q))!=PlaneRelation::OppositeAligned) continue;
                if (!containsPolygon(brushes[a],p,brushes[b],q)
                    || !containsPolygon(brushes[b],q,brushes[a],p)) continue;
                first.categorizationState=second.categorizationState=1;
                removed+=2;break;
            }
        }
    }
    return removed;
}
} // namespace realtimecsg::recovered
