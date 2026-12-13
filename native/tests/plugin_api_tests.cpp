#include "realtimecsg/csg_plugin_api.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <chrono>
#include <iostream>
#include <stdexcept>
#include <vector>
namespace {
void require(bool ok, const char *message) {
  if (!ok)
    throw std::runtime_error(message);
}
struct Box {
  std::array<Vector3, 8> vertices;
  std::array<BrushMeshHalfEdge, 24> edges{};
  std::array<BrushMeshPolygon, 6> polygons{};
  Box(Vector3 lo, Vector3 hi, int material) {
    vertices = {Vector3{lo.x, lo.y, lo.z}, {hi.x, lo.y, lo.z},
                {hi.x, hi.y, lo.z},        {lo.x, hi.y, lo.z},
                {lo.x, lo.y, hi.z},        {hi.x, lo.y, hi.z},
                {hi.x, hi.y, hi.z},        {lo.x, hi.y, hi.z}};
    int faces[6][4] = {{3, 2, 1, 0}, {4, 5, 6, 7}, {0, 1, 5, 4},
                       {1, 2, 6, 5}, {2, 3, 7, 6}, {3, 0, 4, 7}};
    for (int p = 0; p < 6; ++p) {
      polygons[p].firstEdge = p * 4;
      polygons[p].edgeCount = 4;
      polygons[p].polygonID = 100 + p;
      polygons[p].surface.UV0 = {{1, 0, 0, .25f}, {0, 1, 1, -.5f}};
      polygons[p].layers = {LayerUsageFlags_RenderReceiveCastShadows, material,
                            material + 100, 0};
      for (int c = 0; c < 4; ++c) {
        int twin = -1;
        for (int q = 0; q < 6; ++q)
          for (int d = 0; d < 4; ++d)
            if (faces[p][c] == faces[q][(d + 3) % 4] &&
                faces[p][(c + 3) % 4] == faces[q][d])
              twin = q * 4 + d;
        edges[p * 4 + c] = {faces[p][c], twin};
      }
    }
  }
  int create() {
    return CreateBrushMesh(71, 8, vertices.data(), 24, edges.data(), 6,
                           polygons.data());
  }
};
struct Output {
  std::vector<GeneratedMeshDescription> descriptions;
  double volume = 0;
  float maxY = -INFINITY;
};
Output output(int tree) {
  MeshQuery query{uint32_t(LayerUsageFlags_Renderable) | (1u << 24),
                  uint32_t(LayerUsageFlags_Renderable) |
                      (uint32_t(VertexChannelFlags_All) << 24)};
  int count = -1;
  require(
      GenerateMeshDescriptions(tree, 1, &query, VertexChannelFlags_All, &count),
      "Description generation failed");
  Output result;
  result.descriptions.resize(count);
  require(GetMeshDescriptions(tree, count, result.descriptions.data()),
          "Description copy failed");
  for (const auto &d : result.descriptions) {
    std::vector<int> indices(d.indexCount);
    std::vector<Vector3> positions(d.vertexCount), normals(d.vertexCount);
    std::vector<Vector4> tangents(d.vertexCount);
    std::vector<Vector2> uv(d.vertexCount);
    Vector3 center{}, size{};
    require(GetGeneratedMesh(tree, d.meshQueryIndex, d.subMeshQueryIndex,
                             d.indexCount, indices.data(), d.vertexCount,
                             positions.data(), tangents.data(), normals.data(),
                             uv.data(), &center, &size),
            "Mesh copy failed");
    for (const auto &position : positions)
      result.maxY = std::max(result.maxY, position.y);
    for (int index : indices)
      require(index >= 0 && index < d.vertexCount, "Invalid mesh index");
    for (int i = 0; i < d.indexCount; i += 3) {
      auto a = positions[indices[i]], b = positions[indices[i + 1]],
           c = positions[indices[i + 2]];
      result.volume += (a.x * (double(b.y) * c.z - double(b.z) * c.y) +
                        a.y * (double(b.z) * c.x - double(b.x) * c.z) +
                        a.z * (double(b.x) * c.y - double(b.y) * c.x)) /
                       6;
    }
  }
  return result;
}
void slitEdits() {
  ClearAllNodes();
  int tree=0;
  require(GenerateTree(1800,&tree),"Slit tree failed");
  Box tile({0,0,0},{1,1,1},61);
  const int tileMesh=tile.create();
  for(int y=0;y<8;++y)for(int x=0;x<8;++x){
    int node=0;
    require(GenerateBrush(1801+y*8+x,&node) && SetBrushMeshID(node,tileMesh) &&
            AddChildNode(tree,node),"Slit tile failed");
    Matrix4x4 pose{};pose.values[0]=pose.values[5]=pose.values[10]=pose.values[15]=1;
    pose.values[12]=float(x);pose.values[13]=float(y);
    require(SetNodeLocalTransformation(node,pose.values),"Slit tile transform failed");
  }
  Box slit({-.2f,0,-1},{.2f,8,2},62);
  int cutter=0,cutMesh=slit.create();
  require(cutMesh && GenerateBrush(1900,&cutter) && SetBrushMeshID(cutter,cutMesh) &&
          SetBrushOperationType(cutter,CSGOperationType::Subtractive) &&
          AddChildNode(tree,cutter),"Slit cutter failed");
  Matrix4x4 pose{};pose.values[0]=pose.values[5]=pose.values[10]=pose.values[15]=1;
  pose.values[12]=3.5f;
  auto check=[&](double expected,const char* label){
    require(SetNodeLocalTransformation(cutter,pose.values),"Slit edit failed");
    const auto start=std::chrono::steady_clock::now();
    require(UpdateAllTreeMeshes(),"Slit rebuild failed");
    auto result=output(tree);
    require(std::abs(result.volume-expected)<.001,"Slit edit changed Boolean volume");
    uint64_t signature=1469598103934665603ull;
    for(const auto& d:result.descriptions){
      signature=(signature^uint64_t(d.geometryHashValue))*1099511628211ull;
      signature=(signature^uint64_t(d.surfaceHashValue))*1099511628211ull;
    }
    std::cout<<"65-brush slit "<<label<<": "<<std::chrono::duration<double,std::milli>(
        std::chrono::steady_clock::now()-start).count()<<" ms, signature "<<signature<<"\n";
  };
  check(60.8,"initial");
  pose.values[12]=3.6f;check(60.8,"move");
  pose.values[0]=2;check(57.6,"resize");
  Box taller({-.2f,0,-1},{.2f,9,2},62);
  require(UpdateBrushMesh(cutMesh,8,taller.vertices.data(),24,taller.edges.data(),6,
          taller.polygons.data()),"Slit source edit failed");
  check(57.6,"source-edit");
  ClearAllNodes();
}
void largeTreeEdits() {
  ClearAllNodes();
  int tree=0, last=0, lastMesh=0;
  require(GenerateTree(800,&tree),"Large edit tree failed");
  constexpr int count=192;
  for(int i=0;i<count;++i) {
    // Touching pairs test shared faces; pairs are spread across the map.
    const float x=(i/2%16)*4.f+(i%2), z=(i/32)*4.f;
    Box box({0,0,0},{1,1,1},51);
    int mesh=box.create(), node=0;
    require(mesh && GenerateBrush(801+i,&node) && SetBrushMeshID(node,mesh) &&
                AddChildNode(tree,node),"Large edit brush failed");
    Matrix4x4 pose{};
    pose.values[0]=pose.values[5]=pose.values[10]=pose.values[15]=1;
    pose.values[12]=x; pose.values[14]=z;
    require(SetNodeLocalTransformation(node,pose.values),"Large edit pose failed");
    last=node;lastMesh=mesh;
  }
  std::vector<GeneratedMeshDescription> previousDescriptions;
  auto check=[&](double expected,const char* label) {
    const auto start=std::chrono::steady_clock::now();
    require(UpdateAllTreeMeshes(),"Large edit rebuild failed");
    auto result=output(tree);
    require(std::abs(result.volume-expected)<.001,"Large edit changed Boolean volume");
    require(result.descriptions.size()>=3,"Large model was not split into bounded stable chunks");
    if(!previousDescriptions.empty()) {
      require(previousDescriptions.size()==result.descriptions.size(),"Moving brush churned stable mesh chunks");
      std::size_t unchanged=0;
      for(std::size_t i=0;i<previousDescriptions.size();++i)
        if(previousDescriptions[i].geometryHashValue==result.descriptions[i].geometryHashValue
            && previousDescriptions[i].surfaceHashValue==result.descriptions[i].surfaceHashValue)++unchanged;
      require(unchanged>=result.descriptions.size()-2 && unchanged<result.descriptions.size(),
          "Local edit invalidated unrelated mesh chunks or lost its own change");
    }
    previousDescriptions=result.descriptions;
    uint64_t signature=1469598103934665603ull;
    for(const auto& d:result.descriptions) {
      signature=(signature^uint64_t(d.geometryHashValue))*1099511628211ull;
      signature=(signature^uint64_t(d.surfaceHashValue))*1099511628211ull;
    }
    std::cout<<"192-brush "<<label<<": "<<std::chrono::duration<double,std::milli>(
        std::chrono::steady_clock::now()-start).count()<<" ms, signature "<<signature<<"\n";
  };
  check(count,"initial");
  Matrix4x4 pose{};
  pose.values[0]=pose.values[5]=pose.values[10]=pose.values[15]=1;
  pose.values[12]=61;pose.values[14]=20;pose.values[13]=2;
  require(SetNodeLocalTransformation(last,pose.values),"Large move failed");
  check(count,"move");
  pose.values[5]=2;
  require(SetNodeLocalTransformation(last,pose.values),"Large resize failed");
  check(count+1,"resize");
  Box extruded({0,0,0},{1,1,2},51);
  require(UpdateBrushMesh(lastMesh,8,extruded.vertices.data(),24,extruded.edges.data(),6,
                          extruded.polygons.data()),"Large source edit failed");
  check(count+3,"source-edit");
  ClearAllNodes();
}
} // namespace
int main() {
  try {
    UnityMethods callbacks{};
    callbacks.debugLogError = [](const char *message, int32_t) {
      std::cerr << message << '\n';
    };
    RegisterMethods(&callbacks);
    static_assert(sizeof(BrushMeshPolygon) == 68 &&
                  sizeof(SurfaceDescription) == 40 &&
                  sizeof(GeneratedMeshDescription) == 48);
    static_assert(
        VertexChannelFlags_Position == 0 && VertexChannelFlags_Tangent == 2 &&
        VertexChannelFlags_Normal == 4 && VertexChannelFlags_All == 14);
    ClearAllNodes();
    int tree = 0, a = 0, b = 0;
    require(GenerateTree(1, &tree) && GenerateBrush(2, &a) &&
                GenerateBrush(3, &b),
            "Node creation failed");
    Box box({-1, -1, -1}, {1, 1, 1}, 41),
        cutter({-.5f, -.5f, -2}, {.5f, .5f, 2}, -17);
    int am = box.create(), bm = cutter.create();
    require(am > 0 && bm > 0, "Valid source mesh rejected");
    require(SetBrushMeshID(a, am) && SetBrushMeshID(b, bm) &&
                AddChildNode(tree, a) && AddChildNode(tree, b),
            "Source attach failed");
    require(!AddChildNode(a, tree) && GetParentOfNode(a) == tree,
            "Invalid hierarchy changed state");
    const double expected[] = {10, 6, 2};
    for (int operation = 0; operation < 3; ++operation) {
      require(SetBrushOperationType(b, CSGOperationType(operation)),
              "Operation rejected");
      require(UpdateAllTreeMeshes(), "Scene update failed");
      require(IsNodeDirty(tree),
              "Tree dirty cleared before frontend can read it");
      auto data = output(tree);
      require(std::abs(data.volume - expected[operation]) < 1e-5,
              "Boolean volume differs");
      require(!IsNodeDirty(tree), "Descriptions did not acknowledge output");
      require(!UpdateAllTreeMeshes(), "Idle update did work");
    }
    require(SetBrushOperationType(b, CSGOperationType::Subtractive),
            "Subtract rejected");
    Matrix4x4 matrix{};
    matrix.values[0] = matrix.values[5] = matrix.values[10] =
        matrix.values[15] = 1;
    matrix.values[0] = -1;
    require(SetNodeLocalTransformation(b, matrix.values) &&
                UpdateAllTreeMeshes(),
            "Reflected source rejected");
    require(std::abs(output(tree).volume - 6) < 1e-5,
            "Reflected winding/volume differs");
    matrix.values[0] = 1;
    Vector3 start{-3, 0, 0}, end{3, 0, 0};
    require(RayCastIntoTreeMultiCount(tree, &start, &end, matrix.values, 0, 1,
                                      nullptr, 0) > 0,
            "Visible triangle picking failed after descriptions");
    require(RayCastIntoTreeMultiCount(tree,&start,&end,matrix.values,123456,1,nullptr,0)==0,
            "Picking ignored its layer filter");
    const int ignoredBrushes[]={a,b};
    require(RayCastIntoTreeMultiCount(tree,&start,&end,matrix.values,0,1,ignoredBrushes,2)==0,
            "Picking ignored its excluded brush list");
    Vector3 missedStart{-3,100,100},missedEnd{3,100,100};
    require(RayCastIntoTreeMultiCount(tree,&missedStart,&missedEnd,matrix.values,0,1,nullptr,0)==0,
            "Picking reported a missed triangle");
    const int visibleHits=RayCastIntoTreeMultiCount(tree,&start,&end,matrix.values,41,1,nullptr,0);
    std::vector<CSGTreeBrushIntersection> hits(static_cast<std::size_t>(visibleHits));
    require(visibleHits>0 && RayCastMultiGet(visibleHits,hits.data()),"Filtered picking lost its output");
    for(int i=1;i<visibleHits;++i)require(hits[i-1].intersection.distance<=hits[i].intersection.distance,
        "Picking changed nearest-hit order");
    CSGTreeBrushIntersection hit{};
    require(RayCastIntoBrush(a, &start, &end, matrix.values, 1, &hit) &&
                hit.brushUserID == 2,
            "Source picking failed");
    Vector2 low{}, high{}, uv{};
    require(GetSurfaceMinMaxTexCoords(a, 100, matrix, &low, &high),
            "By-value matrix ABI failed");
    require(ConvertWorldToTextureCoord(a, 100, matrix, {-1, -1, -1}, &uv),
            "UV projection failed");
    int vc = 0, vo = 0, vi = 0, io = 0, ii = 0, invalid = 0;
    require(GetBrushOutlineSizes(a, &vc, &vo, &vi, &io, &ii, &invalid) &&
                vc == 8 && vo == 24,
            "Source outline differs");
    auto invalidBox = box;
    invalidBox.edges[0].twinIndex = 0;
    require(invalidBox.create() == 0, "Malformed topology accepted");
    int branch = 0;
    require(GenerateBranch(4, &branch) && AddChildNode(branch, b) &&
                AddChildNode(tree, branch),
            "Reparent failed");
    require(!AddChildNode(branch, branch), "Cycle accepted");
    require(DestroyNode(branch) && IsNodeIDValid(b) && GetParentOfNode(b) == 0,
            "Destroy must detach rather than destroy children");
    require(UpdateAllTreeMeshes() && std::abs(output(tree).volume - 8) < 1e-5,
            "Detached brush remained in scene");
    // Generate previews and Undo leave a valid empty operation beside a solid.
    require(GenerateBranch(5, &branch) && AddChildNode(tree, branch),
            "Empty preview group registration failed");
    for (int operation = 0; operation < 3; ++operation) {
      require(SetBranchOperationType(branch, CSGOperationType(operation)) &&
                  UpdateAllTreeMeshes(), "Empty preview group build failed");
      require(std::abs(output(tree).volume - (operation == 2 ? 0 : 8)) < 1e-5,
              "Empty group lost Boolean semantics");
    }
    require(SetBranchOperationType(branch, CSGOperationType::Additive) &&
                AddChildNode(branch, b) && UpdateAllTreeMeshes(),
            "Cutter-only group build failed");
    require(std::abs(output(tree).volume - 8) < 1e-5,
            "Cutter-only group must be empty");
    require(SetBrushOperationType(b, CSGOperationType::Additive) &&
                UpdateAllTreeMeshes() &&
                std::abs(output(tree).volume - 10) < 1e-5,
            "Preview group failed to become a solid");
    require(DestroyNode(b) && UpdateAllTreeMeshes() &&
                std::abs(output(tree).volume - 8) < 1e-5,
            "Preview removal failed to restore empty group");
    require(DestroyNode(a) && UpdateAllTreeMeshes(),
            "Empty tree update failed");
    require(output(tree).descriptions.empty(), "Empty tree kept stale meshes");
    ClearAllNodes();
    require(GetNodeCount() == 0 && GetBrushMeshCount() == 0,
            "Clear retained objects");
    // A triangular prism has 18 halfedges: workspace capacities still need
    // rounding to the recovered allocator's required multiple of four.
    std::vector<Vector3> prism = {{0, 0, -1}, {1, 0, -1}, {0, 1, -1},
                                  {0, 0, 1},  {1, 0, 1},  {0, 1, 1}};
    std::vector<std::vector<int>> faces = {
        {2, 1, 0}, {3, 4, 5}, {0, 1, 4, 3}, {1, 2, 5, 4}, {2, 0, 3, 5}};
    std::vector<BrushMeshHalfEdge> edges;
    std::vector<BrushMeshPolygon> polygons;
    for (size_t p = 0; p < faces.size(); ++p) {
      BrushMeshPolygon polygon{};
      polygon.firstEdge = int(edges.size());
      polygon.edgeCount = int(faces[p].size());
      polygon.polygonID = int(p);
      polygon.layers.layerUsage = LayerUsageFlags_Renderable;
      polygons.push_back(polygon);
      for (int v : faces[p])
        edges.push_back({v, -1});
    }
    for (size_t p = 0; p < faces.size(); ++p)
      for (size_t c = 0; c < faces[p].size(); ++c)
        for (size_t q = 0; q < faces.size(); ++q)
          for (size_t d = 0; d < faces[q].size(); ++d)
            if (faces[p][c] ==
                    faces[q][(d + faces[q].size() - 1) % faces[q].size()] &&
                faces[p][(c + faces[p].size() - 1) % faces[p].size()] ==
                    faces[q][d])
              edges[polygons[p].firstEdge + c].twinIndex =
                  polygons[q].firstEdge + int(d);
    int prismMesh =
        CreateBrushMesh(91, int(prism.size()), prism.data(), int(edges.size()),
                        edges.data(), int(polygons.size()), polygons.data());
    require(prismMesh > 0 && GenerateTree(92, &tree) && GenerateBrush(93, &a) &&
                SetBrushMeshID(a, prismMesh) && AddChildNode(tree, a),
            "Prism registration failed");
    require(UpdateAllTreeMeshes() && std::abs(output(tree).volume - 1) < 1e-5,
            "Prism build/capacity alignment failed");
    auto invalidPrism = prism;
    invalidPrism[0].x += .25f;
    require(UpdateBrushMesh(prismMesh, int(prism.size()), invalidPrism.data(),
                            int(edges.size()), edges.data(),
                            int(polygons.size()), polygons.data()),
            "Topology-valid source update rejected");
    require(!UpdateAllTreeMeshes() && !IsNodeDirty(tree) &&
                !UpdateAllTreeMeshes(),
            "Failed geometry kept rebuilding in idle");
    require(std::abs(output(tree).volume - 1) < 1e-5,
            "Failed geometry lost last good snapshot");
    require(UpdateBrushMesh(prismMesh, int(prism.size()), prism.data(),
                            int(edges.size()), edges.data(),
                            int(polygons.size()), polygons.data()) &&
                UpdateAllTreeMeshes(),
            "Valid source did not recover after error");
    require(std::abs(output(tree).volume - 1) < 1e-5,
            "Recovered prism volume differs");
    ClearAllNodes();
    // A small valid face must not be called degenerate because of an absolute
    // float area-squared cutoff. A truly collapsed face must still be rejected.
    Box tiny({0, 0, 0}, {.000001f, .000001f, .000001f}, 41);
    int tinyMesh = tiny.create();
    require(tinyMesh && GenerateTree(101, &tree) && GenerateBrush(102, &a) &&
                SetBrushMeshID(a, tinyMesh) && AddChildNode(tree, a),
            "Tiny box registration failed");
    require(UpdateAllTreeMeshes() && !output(tree).descriptions.empty(),
            "Small valid winding was rejected");
    auto collapsed = tiny;
    for (auto &v : collapsed.vertices) v.z = 0;
    require(UpdateBrushMesh(tinyMesh, 8, collapsed.vertices.data(), 24,
                            collapsed.edges.data(), 6, collapsed.polygons.data()),
            "Collapsed source topology update failed");
    require(!UpdateAllTreeMeshes(), "Zero-area polygon was accepted");
    require(UpdateBrushMesh(tinyMesh, 8, tiny.vertices.data(), 24,
                            tiny.edges.data(), 6, tiny.polygons.data()) &&
                UpdateAllTreeMeshes() && !output(tree).descriptions.empty(),
            "Tiny box failed to recover after collapse");
    ClearAllNodes();
    // Many independent clipping planes need substantially more workspace than
    // the largest source brush plus a fixed 512 vertices.
    require(GenerateTree(201, &tree), "Capacity scene tree failed");
    Box floor({-16, -.5f, -16}, {16, .5f, 16}, 41);
    int floorMesh = floor.create(), floorNode = 0;
    require(floorMesh && GenerateBrush(202, &floorNode) &&
                SetBrushMeshID(floorNode, floorMesh) && AddChildNode(tree, floorNode),
            "Capacity scene floor failed");
    Box bar({-10, -.05f, -.1f}, {10, .05f, .1f}, 41);
    int barMesh = bar.create();
    std::vector<int> bars;
    for (int i = 0; i < 12; ++i) {
      int id = 0;
      require(GenerateBrush(203 + i, &id) && SetBrushMeshID(id, barMesh) &&
                  AddChildNode(tree, id), "Capacity scene bar failed");
      Matrix4x4 pose{};
      const double angle = i * std::acos(-1.0) / 12;
      pose.values[0] = pose.values[10] = float(std::cos(angle));
      pose.values[2] = -float(std::sin(angle));
      pose.values[8] = float(std::sin(angle));
      pose.values[5] = pose.values[15] = 1;
      pose.values[13] = 2 + i * .25f;
      require(SetNodeLocalTransformation(id, pose.values), "Capacity scene transform failed");
      bars.push_back(id);
    }
    require(UpdateAllTreeMeshes(), "Clipping workspace failed for 13 small source brushes");
    require(std::abs(output(tree).volume - 1028.8) < .01,
            "Capacity scene volume differs");
    Matrix4x4 moved{};
    moved.values[0] = moved.values[5] = moved.values[10] = moved.values[15] = 1;
    moved.values[13] = 8;
    require(SetNodeLocalTransformation(bars[0], moved.values) && UpdateAllTreeMeshes(),
            "Capacity scene move kept a stale snapshot");
    auto movedOutput = output(tree);
    require(std::abs(movedOutput.volume - 1028.8) < .01 && movedOutput.maxY > 8.04f,
            "Capacity scene move changed volume");
    const auto moveStart = std::chrono::steady_clock::now();
    for (int frame = 0; frame < 5; ++frame) {
      moved.values[13] = 8 + frame * .1f;
      require(SetNodeLocalTransformation(bars[0], moved.values) &&
                  UpdateAllTreeMeshes(), "Repeated drag rebuild failed");
      require(std::abs(output(tree).volume - 1028.8) < .01,
              "Repeated drag changed Boolean volume");
    }
    const auto moveMs = std::chrono::duration<double, std::milli>(
        std::chrono::steady_clock::now() - moveStart).count();
    std::cout << "Five drag rebuilds: " << moveMs << " ms\n";
    {
    // Regression: one heavily clipped floor must not multiply its enlarged
    // workspace by hundreds of unrelated small brushes. This failed at the
    // former global 256 MiB check even though only one brush needed growth.
    Box crossing({-40,-.05f,-.1f},{40,.05f,.1f},41);
    const int crossingMesh=crossing.create();
    for(int i=0;i<64;++i) {
      int node=0;
      require(GenerateBrush(3000+i,&node) && SetBrushMeshID(node,crossingMesh)
          && AddChildNode(tree,node),"Dense workspace crossing failed");
      const double angle=i*std::acos(-1.0)/64;
      Matrix4x4 pose{};
      pose.values[0]=pose.values[10]=float(std::cos(angle));
      pose.values[2]=-float(std::sin(angle));pose.values[8]=float(std::sin(angle));
      pose.values[5]=pose.values[15]=1;pose.values[13]=.5f;
      require(SetNodeLocalTransformation(node,pose.values),"Dense workspace crossing transform failed");
    }
    require(UpdateAllTreeMeshes(),"Dense workspace baseline failed");
    const double denseVolume=output(tree).volume;
    Box distant({-.5f,-.5f,-.5f},{.5f,.5f,.5f},41);
    const int distantMesh=distant.create();
    require(distantMesh!=0,"Large workspace decoy mesh failed");
    for(int i=0;i<289;++i) {
      int node=0;
      require(GenerateBrush(1000+i,&node) && SetBrushMeshID(node,distantMesh)
          && AddChildNode(tree,node),"Large workspace decoy failed");
      Matrix4x4 pose{};
      pose.values[0]=pose.values[5]=pose.values[10]=pose.values[15]=1;
      pose.values[12]=100+3.f*i;
      require(SetNodeLocalTransformation(node,pose.values),"Large workspace decoy transform failed");
    }
    require(UpdateAllTreeMeshes(),"366-brush workspace exhausted");
    require(std::abs(output(tree).volume-(denseVolume+289))<.02,"366-brush workspace volume differs");
    constexpr int sides=32;
    std::vector<Vector3> cylinderVertices;
    for(int ring=0;ring<2;++ring)for(int i=0;i<sides;++i) {
      const double angle=2*std::acos(-1.0)*i/sides;
      cylinderVertices.push_back({float(std::cos(angle)),float(ring*2),float(std::sin(angle))});
    }
    std::vector<std::vector<int>> faces(2);
    for(int i=0;i<sides;++i) { faces[0].push_back(i);faces[1].push_back(2*sides-1-i); }
    for(int i=0;i<sides;++i)faces.push_back({i,sides+i,sides+(i+1)%sides,(i+1)%sides});
    std::vector<BrushMeshHalfEdge> cylinderEdges;
    std::vector<BrushMeshPolygon> cylinderPolygons;
    for(const auto& face:faces) {
      BrushMeshPolygon polygon{};polygon.firstEdge=int(cylinderEdges.size());polygon.edgeCount=int(face.size());
      polygon.surface.UV0={{1,0,0,0},{0,1,0,0}};
      polygon.layers={LayerUsageFlags_RenderReceiveCastShadows,41,141,0};
      cylinderPolygons.push_back(polygon);
      for(int v:face)cylinderEdges.push_back({v,-1});
    }
    for(const auto& p:cylinderPolygons)for(int c=0;c<p.edgeCount;++c) {
      auto& e=cylinderEdges[p.firstEdge+c];
      const int previous=cylinderEdges[p.firstEdge+(c+p.edgeCount-1)%p.edgeCount].vertexIndex;
      for(const auto& q:cylinderPolygons)for(int d=0;d<q.edgeCount;++d)
        if(cylinderEdges[q.firstEdge+d].vertexIndex==previous &&
            cylinderEdges[q.firstEdge+(d+q.edgeCount-1)%q.edgeCount].vertexIndex==e.vertexIndex)
          e.twinIndex=q.firstEdge+d;
      require(e.twinIndex>=0,"Cylinder twin missing");
    }
    const int cylinderMesh=CreateBrushMesh(2000,int(cylinderVertices.size()),cylinderVertices.data(),
        int(cylinderEdges.size()),cylinderEdges.data(),int(cylinderPolygons.size()),cylinderPolygons.data());
    int cylinder=0;
    require(cylinderMesh && GenerateBrush(2000,&cylinder) && SetBrushMeshID(cylinder,cylinderMesh)
        && AddChildNode(tree,cylinder),"367th cylinder creation failed");
    Matrix4x4 cylinderPose{};
    cylinderPose.values[0]=cylinderPose.values[5]=cylinderPose.values[10]=cylinderPose.values[15]=1;
    const double cylinderVolume=sides*std::sin(2*std::acos(-1.0)/sides);
    for(int move=0;move<3;++move) {
      cylinderPose.values[13]=60.f+move*2;
      require(SetNodeLocalTransformation(cylinder,cylinderPose.values) && UpdateAllTreeMeshes(),
          "367-brush cylinder move kept a stale snapshot");
      const auto result=output(tree);
      require(std::abs(result.volume-(denseVolume+289+cylinderVolume))<.02 && result.maxY>61.99f+move*2,
          "367-brush cylinder geometry did not follow its transform");
    }
    }
    ClearAllNodes();
    // Convex partitioning must not expose render triangulation as source
    // topology. Cylinder caps need one editable n-gon, in either winding.
    std::vector<Vector2> circle;
    for (int i = 0; i < 32; ++i) {
      double angle = i * (2 * std::acos(-1.0) / 32);
      circle.push_back({float(std::cos(angle)), float(std::sin(angle))});
    }
    for (int winding = 0; winding < 2; ++winding) {
      int count = 0, size = 0;
      require(DecomposeStart(32, circle.data(), &count) && count == 1 &&
                  DecomposeGetSizes(1, &size) && size == 32,
              "Convex outline was needlessly triangulated");
      std::vector<Vector2> preserved(32);
      require(DecomposeGetPolygon(0, 32, preserved.data()), "Convex polygon copy failed");
      for (int i = 0; i < 32; ++i)
        require(preserved[i].x == circle[i].x && preserved[i].y == circle[i].y,
                "Convex partition changed source vertex order");
      std::reverse(circle.begin(), circle.end());
    }
    Vector2 concave[] = {{0,0},{2,0},{2,1},{1,1},{1,2},{0,2}};
    int partCount = 0;
    require(DecomposeStart(6, concave, &partCount) && partCount > 1,
            "Concave partition was lost");
    std::vector<int> sizes(partCount);
    require(DecomposeGetSizes(partCount, sizes.data()), "Concave sizes failed");
    double twiceArea = 0;
    for (int p = 0; p < partCount; ++p) {
      std::vector<Vector2> part(sizes[p]);
      require(DecomposeGetPolygon(p, sizes[p], part.data()), "Concave polygon copy failed");
      for (int i = 0; i < sizes[p]; ++i) {
        const auto a = part[i], b = part[(i + 1) % sizes[p]];
        twiceArea += double(a.x) * b.y - double(a.y) * b.x;
      }
    }
    require(std::abs(twiceArea - 6) < 1e-6, "Concave partition changed total area");
    largeTreeEdits();
    slitEdits();
    std::cout << "Plugin ABI, hierarchy, Boolean volumes, reflection, dirty "
                 "lifecycle, picking, UV, outlines and validation passed\n";
  } catch (const std::exception &e) {
    std::cerr << e.what() << '\n';
    return 1;
  }
}
