# Native API

Здесь описаны две разные границы. Unity вызывает legacy-совместимые экспорты из [`csg_plugin_api.h`](../native/include/realtimecsg/csg_plugin_api.h) через C# [`NativeMethodBindings.cs`](../Plugins/Editor/Scripts/Control/Bindings/NativeMethodBindings.cs). Исследовательский API [`recovered_scene.h`](../native/include/realtimecsg/recovered_scene.h) — отдельный интерфейс scene builder с собственной ABI v1. Не передавайте структуры одного API в другой.

## Unity ABI: соглашения и layout

Экспорты имеют C linkage и на стороне Unity вызываются с `CallingConvention.Cdecl`. C# bool без явного `I1` передаётся как 32-битный `BOOL`; поэтому экспортированные функции успеха возвращают `int32_t` со значением 0/1, а параметры-флаги также имеют 32-битную ширину. Это не код возврата scene ABI.

Большинство структур объявлено под `#pragma pack(4)`. Исключение — `GeneratedMeshDescription`, объявленный отдельно под `#pragma pack(8)`; нельзя автоматически применять к нему pack 4. Основные размеры компонентов: `Vector2` 8, `Vector3` 12, `Vector4` 16, `Plane` 16, `AABB` 24, `UVMatrix` 32, `SurfaceDescription` 40, `SurfaceLayers` 16, `BrushMeshHalfEdge` 8, `BrushMeshPolygon` 68, `MeshQuery` 8 байт. Сверяйте фактический layout с заголовком и managed-структурами при любом изменении.

Флаги вершин исторически не последовательны: Position = 0 (позиции всегда выдаются), Tangent = 2, Normal = 4, UV0 = 8. В `MeshQuery.maskAndChannels` младшие 24 бита задают mask, верхний байт — требуемые каналы; в `layers` верхняя часть кодирует индекс параметра. Порядок аргументов и значения enum являются частью совместимого ABI.

Матрицы — 16 float в column-major раскладке, с преобразованием точки `M * p`; native принимает матрицы через указатель в большинстве функций. Два UV-запроса с `Matrix4x4` передают структуру по значению (`ConvertWorldToTextureCoord`, `GetSurfaceMinMaxTexCoords`); `ConvertTextureToWorldCoord` получает указатель на 16 float. В C# для последнего используется `ref Matrix4x4` из-за исторического workaround. Не меняйте passing mode по аналогии с соседней функцией.

## Unity API по группам

Ниже приведён полный набор экспортируемых Unity-точек входа, сгруппированный по назначению. Для точной C-сигнатуры и типов указателей см. заголовок: он является источником ABI. `bool` в перечне означает native `int32_t` 0/1, если не указан иной тип.

**Инициализация и диагностика:** `HasBeenCompiledInDebugMode() -> int32`; `RegisterMethods(const UnityMethods*)`, `ClearMethods()`, `ClearAllNodes()`, `RebuildAll()`, `LogDiagnostics() -> void`. Делегаты в `UnityMethods` предоставляют логирование и получение имени user ID.

**Реестр узлов:** `GenerateTree(userID, outID*)`, `GenerateBranch(userID, outID*)`, `GenerateBrush(userID, outID*)`; `DestroyNode(id)`, `DestroyNodes(count, ids*)`, `DestroyAllNodesWithUserID(userID)`; `IsNodeIDValid(id)`, `GetTypeOfNode(id)`, `GetUserIDOfNode(id)`, `GetNodeCount()`, `GetTreeCount()`, `GetBranchCount()`, `GetBrushCount()`, `GetAllTreeNodes(count, ids*)`, `GetAllTrees(count, ids*)`, `GetParentOfNode(id)`, `GetTreeOfNode(id)`, `FindTreeByUserID(userID)`. Getter ID/count функции возвращают `int32`/`CSGNodeType`; экспорт bool — `int32`.

**Иерархия:** `AddChildNode(parent, child)`, `InsertChildNode(parent, index, child)`, `InsertChildNodeRange(parent, index, count, children*)`, `RemoveChildNode(parent, child)`, `RemoveChildNodeAt(parent, index)`, `RemoveChildNodeRange(parent, index, count)`, `ClearChildNodes(id)`, `SetChildNodes(id, count, children*)`; запросы `GetChildNodeCount(id)`, `GetChildNodeAtIndex(id, index)`, `IndexOfChildNode(id, child)`, `GetChildNodes(id, count, out*, arrayIndex)`, `GetNumberOfBrushesInTree(id)`, `DoesTreeContainBrush(id, brushID)`.

**Dirty, операции и флаги:** `IsNodeDirty(id)`, `SetDirty(id)`, `ClearDirty(id)`; `GetBranchOperationType(id)`, `SetBranchOperationType(id, operation)`, `GetBrushOperationType(id)`, `SetBrushOperationType(id, operation)`, `GetBrushFlags(id)`, `SetBrushFlags(id, flags)`, `SetTreeEnabled(treeID, isEnabled)`, `GetTreeEnabled(treeID)`. Операции: Additive, Subtractive, Intersecting; флаг кисти включает Infinite.

**Преобразования и границы:** `SetNodeLocalTransformation(brushID, float[16]*)`, `GetNodeLocalTransformation(brushID, out*)`, `GetInvNodeLocalTransformation(brushID, out*)`, `GetNodeToTreeSpaceMatrix(nodeID, out*)`, `GetTreeToNodeSpaceMatrix(nodeID, out*)`, `GetBrushBounds(brushID, AABB*)`.

**Геометрия кистей:** `CreateBrushMesh(userID, vertexCount, vertices*, halfEdgeCount, halfEdges*, polygonCount, polygons*) -> int32 meshID`; `UpdateBrushMesh(meshID, counts, arrays*)`, `DestroyBrushMesh(meshID)`, `IsBrushMeshIDValid(meshID)`, `GetBrushMeshCount()`, `GetBrushMeshUserID(meshID)`, `GetAllBrushMeshInstances(count, nodeIDs*)`, `SetBrushMeshID(brushNodeID, meshID)`, `GetBrushMeshID(brushNodeID)`. Создание проверяет конечность координат и UV, парность twin-индексов, непрерывное владение half-edge диапазонами полигонами и согласованность концов twin-рёбер.

**Построение и выдача мешей:** `UpdateAllTreeMeshes()` перестраивает dirty-деревья; `GenerateMeshDescriptions(treeID, queryCount, queries*, channelMask, outCount*)` готовит описание/подмеши по фильтрам; `GetMeshDescriptions(treeID, count, descriptions*)` копирует описания; `GetGeneratedMesh(treeID, meshIndex, subMeshIndex, indexCount, indices*, vertexCount, positions*, tangents*, normals*, uvs*, boundsCenter*, boundsSize*)` копирует запрошенный подмеш. Сначала вызовите `UpdateAllTreeMeshes`, затем `GenerateMeshDescriptions`, прочитайте ровно сообщённые количества и получите массивы подмешей. Positions обязательны; tangent/normal/UV зависят от канальных флагов. Успешный `UpdateAllTreeMeshes` сам по себе не очищает dirty-флаг.

**Raycast и frustum:** `RayCastIntoBrush(brushID, start*, end*, modelToWorld*, ignoreInvisible, hit*)` и `RayCastIntoBrushSurface(brushID, surfaceID, start*, end*, modelToWorld*, hit*)` работают по исходной геометрии кисти; `RayCastIntoTreeMultiCount(treeID, start*, end*, modelToWorld*, layerParameter0, ignoreInvisible, ignoreIDs*, ignoreCount)` возвращает число результатов, затем `RayCastMultiGet(count, hits*)` копирует thread-local результаты. `FindNodesInFrustum(treeID, planeCount, planes*)` возвращает число кистей, после чего `RetrieveUserIDsInFrustum(count, ids*)` и `RetrieveNodesInFrustum(count, ids*)` копируют результаты. Tree raycast использует видимую геометрию snapshot CSG; frustum проверяет исходные вершины кистей.

**Контуры:** `GetBrushOutlineGeneration(brushID) -> uint64`; `GetBrushOutlineSizes(brushID, out vertex/line counts*)`, `GetBrushOutlineValues(brushID, counts, vertices*, line arrays*)`; аналогично `GetSurfaceOutlineSizes(brushID, surfaceID, ...)` и `GetSurfaceOutlineValues(..., visibleTriangles*, ...)`. Соглашение двух вызовов: сперва размеры, затем выделить массивы и запросить данные с теми же count. Контур отражает все рёбра исходной brush mesh; он не является вычисленной границей результата CSG.

**Декомпозиция 2D:** `DecomposeStart(vertexCount, points*, polygonCount*)`, затем `DecomposeGetSizes(polygonCount, sizes*)` и `DecomposeGetPolygon(polygonIndex, vertexCount, points*)`. Результат хранится в thread-local буфере до следующего `DecomposeStart` в этом потоке. Выпуклый контур сохраняется одним полигоном; вогнутый простой контур разбивается на треугольники ear-clipping. Точные дубликаты, неконечные значения и нулевая площадь отклоняются. Самопересечения и отверстия вне поддерживаемого домена: полная проверка простоты контура не реализована, поэтому нельзя считать успешный возврат доказательством корректности произвольного контура.

**UV и координаты:** `ConvertWorldToTextureCoord(brushID, surfaceID, modelToWorld by value, worldPosition by value, uv*)`, `ConvertTextureToWorldCoord(brushID, surfaceID, u, v, modelToWorld float[16]*, x*, y*, z*)`, `GetSurfaceMinMaxTexCoords(brushID, surfaceID, modelToWorld by value, min*, max*)`. Surface ID — `polygonID`, а не обязательно индекс массива. В query-коде world-space флаг приводит к вычислению UV по tree-space позиции, но при подготовке scene snapshot строки UV под этим флагом копируются без преобразования; требуемый перевод world-space текстур на соответствующую систему координат сцены не реализован и остаётся известным ограничением. Остальные проекции считаются в brush-local координатах. В текущей реализации `GetSurfaceMinMaxTexCoords` берёт минимум/максимум по вершинам исходного полигона; матрица передаётся для ABI, но не участвует в вычислении.

**Transform offsets и синхронизированные варианты:** `GenerateTransformOffset(userID) -> int32 ID`, `DestroyTransformOffset(id)`, `DestroyTransformOffsets(count, ids*)`, `IsTransformOffsetIDValid(id)`, `GetTransformOffsetCount()`, `GetUserIDOfTransformOffset(id)`, `GetAllTransformOffsets(count, ids*)`, `SetTransformOffsetLocalTransformation(id, matrix*)`, `GetTransformOffsetLocalTransformation(id, out*)`, `SetNodeTransformOffset(nodeID, offsetID)`, `GetNodeTransformOffset(nodeID)`, `SetNodeSynchronizedWith(nodeID, targetNodeID)`, `GetNodeSynchronizedWith(nodeID)`, `GetNodeSynchronizedOrigin(nodeID)`, `GetAllSynchronizedBrushVariantCount(nodeID)`, `GetAllSynchronizedBrushVariants(nodeID, count, ids*)`. Нынешнее хранилище поддерживает ID и связи; полное соответствие оригинальным правилам применения offsets/synchronization не подтверждено.

## Контракт исходного brush mesh

Compat-вход использует вершины в локальном пространстве brush и polygon spans
в общем массиве halfedges. Полигон задаёт firstEdge/edgeCount, внешний polygonID,
SurfaceDescription и SurfaceLayers. Все рёбра должны принадлежать ровно одному
полигону; twins взаимны и описывают противоположные направления.

halfEdge.vertexIndex — конец ориентированного ребра previous → current.
Это соглашение отличается от варианта start → next; неверная интерпретация
ломает отражения и закрытость даже при формально взаимных twinIndex.
Полигон обходится наружу; плоскости должны согласовываться с выпуклым объёмом.
Отражение в plugin_mesh.cpp меняет и порядок, и конечные вершины рёбер.

CreateBrushMesh копирует входные массивы в реестр. Успешная топологическая
регистрация не означает, что brush пройдёт геометрическую проверку сборщика:
планарность, выпуклость и площадь проверяются далее. ID меша и ID brush-узла
являются разными идентификаторами. userID используется как внешний контекст
Unity; не подменяйте им nodeID или polygonID.

GeneratedMeshDescription имеет размер 48 байт. Индексы meshQueryIndex и
subMeshQueryIndex связывают описание с GetGeneratedMesh. Некоторые поля описания
являются хешами содержимого; это не устойчивые идентификаторы исходного объекта.
Количество элементов в outline buffers означает количество индексов:
линия потребляет два индекса, треугольник — три. Это не число примитивов.

## Исследовательский Scene ABI v1

Это самостоятельный C API из `recovered_scene.h`, предназначенный для исследований и native-клиентов. `rcsg_recovered_scene_abi_version()` возвращает версию. `rcsg_recovered_scene_build(input*, handle*)`, `rcsg_recovered_scene_counts(handle, counts*)`, `rcsg_recovered_scene_copy(handle, buffers*)`, `rcsg_recovered_scene_release(handle)` возвращают 0 при успехе, `-1` для некорректного/неподдерживаемого входа, `-2` при исчерпании capacity/budget, `-3` при другой ошибке. Диагностика `rcsg_recovered_scene_last_error()` — UTF-8 строка, действующая до следующей операции моста в том же потоке.

Scene ABI требует `abiVersion=1`, закрытые выпуклые кисти, contiguous edge spans и один вход на brush node. Вход заимствуется только во время `build`; успешная сборка публикует неизменяемый process-local snapshot с uint64 handle, не указатель. Handle выдаётся/меняется только при успехе и должен быть освобождён один раз. `copy` проверяет capacity всех четырёх буферов до записи; буферы не должны перекрываться. Для пустого канала допустима пара null+0. Ошибки не выпускают C++ исключение наружу.

Все следующие scene-структуры упакованы с Pack=4. Размеры pointer-содержащих
структур в таблице относятся к x86_64:

| Тип | Поля и назначение | Размер |
| --- | --- | --- |
| SceneSurface | Plane, строки uvU/uvV, signed materialId | 52 |
| SceneHalfEdge | vertexIndex, twinIndex | 8 |
| ScenePolygon | firstEdge, edgeCount, surfaceIndex | 12 |
| SceneBrushInput | nodeIndex/brushIndex, указатели и размеры четырёх массивов | 56 |
| SceneBuildInput | abiVersion/rootNode, nodes/children/brushes, четыре бюджета | 60 |
| SceneVertex | position, normal, tangent, uv | 48 |
| SceneSubmesh | materialId, firstIndex, indexCount | 12 |
| SceneTriangleOrigin | brushIndex, surfaceIndex, materialId, uint16 state/flags | 16 |
| SceneCounts | пять количеств, boundsCenter/boundsSize | 44 |
| SceneOutputBuffers | четыре указателя и их capacity | 48 |

SceneBrushInput получает уже приведённые в общее пространство вершины,
плоскости и UV. Входной surfaceIndex индексирует массив поверхностей brush;
brushIndex — уникальный неотрицательный ID источника. В выходном TriangleOrigin
они позволяют найти источник треугольника. Submesh группируется по materialId.
Непосредственный scene builder требует brushCount > 0. Пустое дерево compat
обрабатывает отдельно, без вызова этого построителя.

Unity Plane использует normal·point + distance = 0. Исследовательский Plane —
normal·point - distance = 0. Нельзя копировать distance между ними без учёта знака.

В SceneBuildInput каждое поле maxBrush* задаёт ёмкость рабочего массива на brush,
а не общий лимит сцены. maxBrushEdges должен быть кратен четырём. maxGapSplitsPerBrush
ограничивает устранение зазоров. Самостоятельный клиент задаёт эти бюджеты явно;
compat-слой вычисляет их в plugin_mesh.cpp.

Типичный порядок вызовов:

1. Проверить rcsg_recovered_scene_abi_version.
2. Подготовить вход и вызвать build; читать handle только после кода 0.
3. Запросить counts и выделить четыре достаточных выходных буфера.
4. Вызвать copy; при ошибке получить last_error в том же потоке.
5. Освободить handle один раз, в том числе при неудаче последующего копирования.

Нормали в экспорте плоские, вершины выдаются по углам треугольников. UV-проекция —
dot(row.xyz, commonPosition) + row.w. Дегенеративные UV дают запасной tangent.
Состояние reverse меняет ориентацию и нормаль. Численные slivers могут быть
отброшены отдельным фильтром, описанным в [foundation-bridge](recovery/foundation-bridge.ru.md).

Managed-обёртка этого контракта:
[RecoveredScene.cs](../native/managed/RecoveredScene.cs). FoundationBridge и
RecoveryModel — отдельные клиенты research API; они не заменяют Foundation
DllImport исходного редактора.
