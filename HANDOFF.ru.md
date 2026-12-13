# Передача контекста в новый чат

Дата среза: 18 октября 2026 года. Этот файл можно передать новому агенту вместе
с доступом к репозиторию. Сначала сверить фактические git status и git log:
после составления документа пользователь мог изменить проект.





## Общий пересчёт Place / Generate / Edit (25 октября)

Пользователь сообщил задержки до 1–2 секунд при перемещении и редактировании
в нагруженной сцене. Изменён общий путь, а не только обработчик Box/Place:

- Scene GUI объединяет промежуточные изменения drag до очередного editor update.
  Отложены повторные обходы сцены и публикация mesh, исходные объекты меняются
  сразу. MouseUp явно публикует последнее состояние. Pending-флаг сохраняется
  после завершения scope; принудительное обновление/сохранение синхронизирует
  последнюю форму и Transform даже до очередного editor update.
- Категоризация неизменных brushes повторно использует готовые фрагменты.
  Ключ содержит точные байты исходной геометрии/плоскостей, программы операций
  и только её реальных clipper-зависимостей. Результат сохраняется до opposite
  cleanup, работающего с отдельными копиями. Проверки исходников и scratch
  budgets не обходятся. Новый кеш ограничен 32 MiB payload на модель.
- Gap repair разделён на компоненты по фактическим взаимным surface refs и
  совпадающим линиям; граф проверяется заново перед lookup. Неподходящие внешние
  surface refs сохраняются в результатах, но не связывают независимые расчёты.
  Полная валидация предшествует кешу. Готовые компоненты: ещё до 32 MiB payload.
- Opposite cleanup использует один индекс плоскостей сцены, сохраняя прежний
  порядок (brush,polygon) при совпадении нескольких граней.
- Picking проверяет попадание луча до копирования исходного brush mesh; layer
  filter, ignore list и сортировка ближайших попаданий сохранены.
- Выходные меши группируются по стабильным диапазонам 64 brush IDs внутри
  материала, с пределом 65000 вершин. Локальное изменение не переписывает один
  огромный меш материала целиком. Это увеличивает число generated mesh objects
  в больших моделях; source geometry и операции CSG не меняются.

### Измерения на копии Cinema

В основном Model сохранённой GameScene — 366 исходных brushes. Добавляется
один диагностический куб. Вызываются реальные методы Place.MoveObjects,
GeneratorBox.UpdateCorner и EditModeMeshEdit.DoMoveControlPoints. Положение/ширина
проверяются. Одиночный прогон — 24 изменения по 0,05; серия — 8 промежуточных
изменений между editor updates, 8 серий на режим внутри Scene GUI callback.
Это программное управление: физический picking/человеческая мышь не проверялись.
В копии нет остальных игровых скриптов/ассетов; обе версии сравниваются одинаково.
Диагностический SendEvent пишет GUILayout warnings. Цифры — время обработки,
**не FPS**; между шагами присутствуют обычные editor updates и repaint.

| Режим | Одиночное изменение, было → стало | Серия, было → стало | Native builds на 8 серий |
| --- | --- | --- | --- |
| Place | 160,0 → 94,9 мс | 1331,9 → 95,0 мс | 64 → 8 |
| Generate | 162,6 → 95,8 мс | 1298,7 → 100,1 мс | 64 → 8 |
| Edit | 164,5 → 94,3 мс | 1294,5 → 119,7 мс | 64 → 8 |

Отдельный native stress (366 статичных brushes с плотными пересечениями и
перемещение 367-го цилиндра вне них): медиана сумм фаз 1453,7 → 39,5 мс;
категоризация 1384,2 → 3,7 мс. Первая компиляция программы после добавления
цилиндра дороже. Холодный первичный build экстремальной сцены всё ещё дорог:
эта правка не обещает 60 FPS и не отменяет настоящий пересчёт изменившейся
плотно пересекающейся области. На сохранённой Cinema одиночный шаг остаётся
около 95 мс, поэтому полное исчезновение всех задержек не подтверждено.

Проверки: 27 обычных CTest; 26 ASan/UBSan, detect_leaks=0. 300 seeded C ABI сцен
совпали со старой библиотекой побайтно: геометрия, UV/нормали, provenance, bounds,
error statuses. В unit tests cached/uncached сравниваются при движении через
пересечения, изменении операций/порядка/UV/материалов, образовании/разрыве
стыков и уменьшении бюджета. Проверяется стабильность незатронутых mesh hashes.
Unity smoke: 235 условий, объём 10; проверены коалесцирование, MouseUp, force внутри/после drag, Undo/Redo,
Cancel, сохранение и реальные Unity SharedMesh больших моделей. Итоговые числа
и исходные логи: artifacts/performance-foundation-review/Summary.json.

Пакет artifacts/OpenCSG-OriginalEditor.unitypackage и его копия в Cinema/Assets
обновлены, 260 assets; GUID/importer сохранены, весь production C# сверён с
репозиторием. SHA256:
02f71d449d9720cd81d045c2b589ba279cec7531a1104dd93c8d4991b3d4e6ed.
Нужны импорт с заменой файлов и полный перезапуск Unity: изменены обе .so.
/tmp/opencsg-workspace-smoke содержит диагностический HeavySceneProfile.cs;
его автоматически экспортированный пакет не использовать как канонический.

## Цилиндр и лимит scratch на 366–367 brushes (25 октября)

После добавления/перемещения цилиндра пользователь получил `CSG clipping workspace
exceeds the 256 MiB scratch budget`. Native пересчёт отклонялся, старый mesh
сохранялся, поэтому двигался только исходный каркас.

Причина: прежний buildWithGrowingWorkspace удваивал одинаковые capacities для
**всех** brushes, когда места не хватало одному. Исправлено: отдельный scratch
для каждого brush, рост только исчерпанного массива только у этого brush и повтор
его categorization с неизменных исходников. Сумма выделений остаётся ограниченной
256 MiB, прежний scratch освобождается перед увеличением. Форматные пределы
сохранены. Fixed-capacity scene API и C ABI не меняют свой контракт.

Воспроизведение: floor, 12 прежних bars, 64 пересекающих floor полосы, 289 удалённых
кубов — всего 366 brushes. Тот же новый test executable с библиотеками старого
пакета завершается исходной ошибкой 256 MiB на 366 brushes; с новой библиотекой
проходит. Затем добавляется 32-гранный цилиндр (367-й brush), три перемещения
проверяют итоговый объём и maxY, чтобы исключить движение одного каркаса.
Unit-проверки также подтверждают отказ при недостаточном бюджете, соблюдение
per-brush hard limits и успешную сборку после отказа. Обычные CTest: 27/27;
Unity 2022.3.62f3 с OpenGL: 219 условий, объём 10. ASan/UBSan: 26/26, detect_leaks=0; тяжёлый regression занял 252,68 с. Логи —
в artifacts/workspace-cylinder-review/. Это исправление отказа сборки, не
обещание устранения всех задержек редактирования.

Обновлены обе .so в каноническом unitypackage, прочие 260 assets/metadata
сохранены. SHA256: 0ec4f65feaa0e6a84433c1992bd6453a8186b45d7dfc1186c375224762611a4c.
После импорта **нужен полный перезапуск Unity**, потому что изменён native код.

## Generate в рабочей сцене: двойная пересборка (23 октября, следующая проверка)

Пользователь подтвердил отсутствие заметного улучшения. Установленный Cinema
содержит UpdateCorner: импорт прежней правки подтверждён. Старый GUI replay
нестабилен и не доказывает устранение жалобы.

Новый замер вызывает настоящие изменения Generate Box по 0,05 без квантования
размера в том же Model, где 107 исходных brushes рабочей сцены. Принадлежность
preview этому Model проверяется assertion. Мышь/picking не автоматизированы;
между шагами идут обычные editor updates и repaint.

Найдена другая причина: UpdateExtrudedShape подавлял CheckForChanges, затем
RefreshMeshes строил CSG с прежней native-трансформацией preview. На следующем
editor update новое положение синхронизировалось и запускало ещё одну полную
пересборку. Теперь CheckForChanges вызывается без подавления и синхронизирует
форму/положение до обновления preview. Native код не менялся.

40 фактических изменений: native notifications 80 → 40, сумма native-фаз на
интервал между шагами (медиана после пяти первых шагов) 26,86 → 13,23 мс.
Время самого UpdateCorner практически прежнее: 25,55 → 25,38 мс; ускоряется
последующий editor update, а не сама тяжёлая пересборка. Это **не FPS** и не
доказательство полного устранения задержек. Проверены 219 условий Unity smoke,
включая отсутствие отложенной пересборки после изменения/возврата Generate,
Undo/Redo и Cancel. Объём 10. Артефакты: artifacts/generate-sync-review/.

Канонический пакет и архив в Cinema/Assets заменены; нужен импорт пользователем.
260 assets, GUID/importer и native assets сохранены. SHA256:
c86b3707916868f3d407de64829612bdc682f8d0d937f5d27c2dbdda04efeda2.
Не обещать, что все лаги устранены. Edit этой правкой не менялся.

## Generate Box: уточнение сценария 23 октября

Пользователь уточнил, что задержки возникают **до Create, в Generate**.
Предыдущая правка MoveBoundsCenter/Edge относится к Place и не исправляла этот
сценарий. В Edit задержки тоже есть, по ощущениям пользователя около 25–30 FPS;
ускорение Edit этой правкой не подтверждено.

В GeneratorBox обработчик углового MouseDrag повторно вызывал UpdateBaseShape,
StartExtrudeMode и UpdateExtrudedShape. Теперь UpdateCorner пропускает точно
совпадающий snapped corner, а при изменении готовит полигоны и публикует preview
одним UpdateExtrudedShape. Сохранены разворот buildPlane, центрирование высоты,
Undo/Redo и возврат через противоположный угол. Общий обработчик высоты также
пропускает неизменную проекцию после snapping, сохраняя накопление mouse delta.

В SceneView.SendEvent replay 40 угловых MouseDrag, grid 1, ширина 2 → 4:
в копии Cinema 160 native build notifications → 6; исходный сравнительный прогон
дал медиану SendEvent 73,07 → 2,23 мс, максимум 101,93 → 41,66 мс.
Это время обработки события, **не FPS**. Пересчёт при настоящем изменении размера
остаётся синхронным и способен задерживать кадр. Счётчик повторного прогона
восстанавливается между сценами; дополнительные диагностические прогоны и
их ограничения описаны в artifacts/generate-drag-review/Summary.json.

Полный Unity smoke с OpenGL: 217 условий, объём 10; проверены corner resize,
неизменные координаты без копирования геометрии/пересборки, Undo/Redo, возврат,
пересечение противоположного угла и Cancel. Native код не менялся.
Пакет artifacts/OpenCSG-OriginalEditor.unitypackage: 260 assets, C# совпадает с
репозиторием, GUID/importer сохранены. Изменены Generator.Box.cs и
Generator.ExtrudedBase.cs. SHA256:
30fcec45fc0a885a4ee8ac52f52030ea4ddeaa5ef62f251e027a6a38afc7cd35.
Архив заменён в Cinema/Assets; это не импорт установленного frontend.

## Предыдущее исправление 23 октября: MouseDrag в Place

После предыдущего пакета пользователь подтвердил: пустая сцена работает нормально,
рабочая тормозит. Найдено, что MoveBoundsCenter/Edge на каждом MouseDrag повторяли
изменение источника даже при неизменном snapped offset. EditMode.Place.cs теперь
пропускает начальный нулевой/повторный offset до Undo/копий/dirty; точное сравнение,
возврат к нулю и сброс состояния при новом жесте/selection/Undo сохранены.

В SceneView.SendEvent replay 40 событий, grid 1, ширина 2 → 4: CSG rebuilds 40 → 2,
медианный интервал в копии Cinema 33,42 → 8,22 мс. Максимум 46,63 → 36,49 мс:
настоящие пересчёты всё ещё дают пики, всех лагов не обещать. Начальный handle
задавался скриптом, физический picking не автоматизирован. Полный Unity smoke
с OpenGL — 205 условий, объём 10; native код прежний. Логи/скрипт/отчёты находятся
в artifacts/drag-event-review/. Smoke проект: /tmp/opencsg-drag-smoke.
/tmp/opencsg-video-unity содержит диагностически изменённый frontend: не экспортировать.

Канонический unitypackage обновлён по EditMode.Place.cs; native assets прежние,
260 assets, весь C# сверён, GUID/importer metadata сохранены. SHA256:
3bad37dc9fb867af4d2b3fff940856337a2550102beed4adfdfbea35cf690a8f.
Пакет уже заменён в Cinema/Assets/OpenCSG-OriginalEditor.unitypackage, .meta сохранён,
хеш проверен. Это копирование архива; импорт в установленный плагин не выполнялся.
Пользователь прервал долгое ожидание словами «ты че виснешь»; отвечать кратко.

## Дополнение 23 октября: видео с задержками растягивания

Видео `/home/angel/video.mp4`, 32 секунды, 400×400: край brush двигается рывками
при изменении размера. Пользователь подтвердил Linux у обоих и такой же симптом
у себя. Cinema .so совпадали с пакетом от 21 октября. Работали с изолированной
копией сохранённой GameScene в `/tmp/opencsg-video-unity`, исходный Cinema не меняли.

Добавлены кеш программ категоризации (точные дерево/target/Outside hints,
4 MiB payload) и второй ключ preparation после FindBrushEdges: одинаковые
входы Create/Optimize позволяют сохранить результат при изменении дальнего края
соседа. Второй ключ входит в прежние 64 MiB. Unity UpdateMeshes теперь имеет
Profiler sample RealtimeCSG.NativeBuild и корректно включает native время в text.

Программный Unity resize replay шести длинных boxes: из 36 шагов исключены
шесть первых, медиана оставшихся 30 — 40,44 → 33,49 мс, native 26,87 → 22,00 мс.
Это batchmode/nographics, без реальной мыши и SceneView repaint; рывки ещё нельзя
считать полностью устранёнными. В копии 186 активных brushes сцены, в основном
профилируемом дереве — 107. Первый вариант только с program cache не дал
убедительного Unity выигрыша. Подробности — docs/performance.ru.md.

Прошли 27 обычных CTest, 26 ASan/UBSan (detect_leaks=0), 80 differential сцен,
свежий полный Unity smoke с OpenGL: 186 условий, объём 10. Отдельные RenderSmoke
и ReloadSmoke не повторяли. Логи, диагностический C# скрипт и отчёт находятся в
artifacts/video-resize-review/; игровые данные из artifacts не коммитить.

Канонический artifacts/OpenCSG-OriginalEditor.unitypackage обновлён: обе .so и
InternalCSGModelManager.UpdateMeshes.cs; 260 assets, весь C# соответствует
исходникам, GUID и importer metadata предыдущего пакета сохранены. SHA256:
672da6ddbf4278bde17c57fc2e133a733d8826b7ee23eb4bcabe7903b41bbb07.
В Cinema не копировали и не импортировали, коммитов/push не делали.
Build-каталоги: /tmp/opencsg-video-build и /tmp/opencsg-video-sanitized.

## Дополнение 21 октября: лаги при создании щели после первого ускорения

Пользователь подтвердил restart; installed .so совпадала с первой сборкой.
Вторая оптимизация и доказательства подробно описаны в docs/performance.ru.md.
Работали без Unity/MCP. На извлечённой геометрии Model из Cinema (107 brushes,
упрощённые UV/материал IDs, без prefab expansion) шаги cutter 63 мс → 17–19 мс.
Восемь состояний дали одинаковые volume/material group count/geometry hashes,
ещё 80 differential сцен совпали побайтно. 27 обычных и 26 sanitizer CTest прошли.

Главные изменения: plane_vertex_removal/pass и two_surface_pass используют
внутренний рабочий проход без вложенных mesh/context copies; публичные вызовы
сохранили атомарность. convex_csg индексирует opposite-plane candidates по distance.
convex_mesh_preparation получил polygon AABB, ленивые refs и caller-owned точный
ConvexPreparationCache с 64 MiB учитываемого payload на tree. Ключ включает
categorization/geometry, own planes, neighbor bounds/planes/IDs, не только hash.
plugin_mesh хранит shared cache в snapshot и сохраняет его при GenerateMeshDescriptions.
Scene C ABI/layout прежние; C++ overloads добавлены, uncached API сохранены.
Полной incremental CSG пока нет; gap repair и экспорт ещё пересчитываются.

OPENCSG_PROFILE=1 печатает этапы native build в stderr, по умолчанию молчит.
Локальные replay/экстрактор в artifacts/native-cinema-replay содержат геометрию
игры: не коммитить их в публичный репозиторий. Исходная сцена не менялась.
Канонический пакет обновлён offline, проверены обе .so, 260 assets и C#.
SHA256 cffd0456a46652b8ed41a3c6aa238ab7a80836dfc9cd1141dda8c8822e1d5c90.
Копия уже в Cinema/Assets/OpenCSG-OriginalEditor.unitypackage; импорт/restart
пользователь выполняет сам. Ничего нового не коммитили/не пушили.

## Обновление 21 октября: задержки редактирования

Исправлено ядро без запуска Unity, по просьбе пользователя. В scene_build.cpp
добавлены консервативные Outside hints по отделяющей plane/AABB с допуском
и проверкой Separate; в convex_mesh_preparation.cpp FindBrushEdges и storage
ограничены AABB-соседями. Полный rebuild остаётся, инкрементальной сборки нет.
192-brush initial/move/resize/source-edit: около 2,5 с → 24–38 мс.
Совпали хеши выходной геометрии/атрибутов для четырёх состояний; ещё 80 сцен
совпали побайтно с прежней shared library. 27 обычных и 26 sanitizer тестов
прошли. Подробности/логи: docs/performance.ru.md. Предыдущие 186 Unity checks
не запускались с новым ядром — не выдавать их за свежий прогон.

Канонический пакет artifacts/OpenCSG-OriginalEditor.unitypackage обновлён offline
с заменой двух .so и сохранением GUID/importer/C#. 260 assets проверены.
SHA256: 26c286200a40ae2e81e55dfa3c73b42ad303a47621b840eabb8dc029e5bddcca.
В Cinema в этот день ничего не копировали/не импортировали/не коммитили.
Вложенный пакет OriginalEditor-Capacity ниже исторический, не последний.

## Обновление 20 октября: перетаскивание материалов

См. docs/status.ru.md, раздел о DragPerform/ExitGUI и промежуточных digon.
Новые изменения: SceneDragToolManager.cs, SceneDragTool.Materials.cs,
triangulation.cpp, mesh_creation_tests.cpp, unity_original_editor_smoke.cs.
Unity smoke расширен до 186 условий; назначение двум материалам подряд,
preview/commit, render material, отмена, Undo/Redo. Цель переноса задаётся
программно, физический picking на Cinema этим не проверен.
27 обычных и 26 sanitizer CTest прошли (без leak detection).
Последний лог: artifacts/original-editor-material-drag.log.
Пакет artifacts/OpenCSG-OriginalEditor.unitypackage проверен: 260 assets,
две .so совпадают со сборкой; исправленный drag frontend совпадает с исходниками.
SHA256: be279d59a14337c29e44aee9a1954ae78867c4807b7b83b14212c525bd74e035.
Копия помещена в Cinema/Assets/OpenCSG-OriginalEditor.unitypackage;
это ещё не импорт в Unity. Нужны ручной импорт и полный restart.
Точный источник шума на скриншоте Cinema ещё не воспроизведён.

В Cinema ранее закоммичено и отправлено обновление 19 октября: ee7f7c3,
ветка main. Нынешние правки 20 октября этим коммитом не покрыты.
Внешний репозиторий проверяли, Windows DLL сохранена; более старое утверждение
ниже, что Cinema не открывался/не проверялся, относится к прошлому срезу.

## Обновление 19 октября: видимый каркас без нового меша

Пользователь сообщил Preallocated vertices exhausted, отставание меша от
перемещаемого контура и невидимый новый куб в игровой сцене. Ошибка воспроизведена
нативным тестом на 13 простых brushes до исправления. В plugin_mesh.cpp добавлен
buildWithGrowingWorkspace: повтор только для исчерпания vertices/edge chunks/polygons,
удвоение ёмкостей, сохранены пределы 65535/262140/65535 и введён бюджет 256 MiB
preallocated scratch на все brushes. Не продолжать частично выполненный split.
Самостоятельный scene ABI по-прежнему соблюдает явные ёмкости без автоповтора.

Последний проект теперь artifacts/OriginalEditor-Capacity. Отчёт: 134 условия,
итоговый контрольный объём 10, сцена Assets/OpenEditorOutput 1/OriginalEditor.unity.
Временная stress-сцена проверяет объём 1028.8, перемещение и новый куб до 1029.8,
актуальные вершины MeshFilter и видимую текстуру на изолированном рендере куба.
Изображение ClippingCapacityRender.png; лог artifacts/original-editor-capacity.log.
Все 27 обычных и 26 ASan/UBSan тестов прошли после исправления.

Пакет artifacts/OpenCSG-OriginalEditor.unitypackage обновлён из Capacity-проекта
и проверен по хешам обеих библиотек. Старый Fixed-проект ниже — исторический.
Перед началом этого исправления в дереве уже были локальные правки Place и
fallback нормали в plugin_mesh.cpp; они сохранены. Все новые изменения после
fce17ae пока не закоммичены. Дальнейшие разделы описывают предыдущий срез 18 октября.

## Ускорение перемещения после исправления переполнения

В convex_csg.cpp добавлен prepass clipFragment: полное отделение грани хотя бы
одной плоскостью клиппера возвращает Outside до разрезания другими плоскостями.
Используются прежние coplanarity/alignment допуски. Это убирает лишнюю фрагментацию
для непересекающихся частей сцены. В тесте 13 brushes пять drag-пересчётов
с выдачей мешей: 1175.18 мс до и 8.5937 мс после, один сравнительный прогон.
Не переносить этот коэффициент на FPS или произвольную игровую сцену.
Таймер добавлен в plugin_api_tests, временного pass/fail порога нет.
Подробности: docs/performance.ru.md. Все существующие локальные изменения сохранены.

## Цель пользователя

Сохранить широкий функционал RealtimeCSG и исходный C# редактор для Unity
2022 LTS и далее, устранить зависимость Linux от закрытого native-модуля.
Предпочтительное направление — исследование оригинального ядра и открытая
реализация установленных алгоритмов/поведения, а не упрощённый box-only редактор.

У пользователя и одного друга Linux, у другого Windows; у команды один
репозиторий игрового проекта. Для них важны общий формат сцен и совместная работа.
Пользователь хочет прямые ответы без обещаний полного паритета и без выдуманных
процентов готовности. Документация — без смайлов и лишней воды.

## Репозиторий и Git

- Рабочая копия разработки: /home/angel/OpenCSG.
- Основная ветка: main.
- Последний коммит кода на момент составления: fce17ae,
  Add open Linux backend and original Unity editor integration.
- Предыдущий импорт: 98e9547.
- dev осталась на старом импорте; не переключаться на неё как на более свежую.
- После fce17ae в этом чате дописана документация и этот handoff.
  На момент передачи это отдельные изменения рабочего дерева; проверить status,
  не считать их автоматически закоммиченными или отправленными.
- artifacts/ и .unitypackage исключены из Git. Свежий clone их не содержит.
- Игровой репозиторий команды — другой проект, его путь здесь не установлен.
  Не применять к нему команды из этой рабочей копии по предположению.

Ранее пользователь просил закоммитить все тогдашние изменения в main; это
выполнено коммитом fce17ae. Push и публичность репозитория управлялись пользователем;
перед новыми действиями проверять фактическое состояние и текущую инструкцию.

## Что работает сейчас

Главный результат — исходный RealtimeCSG C# frontend с открытым совместимым
Linux backend. Используются настоящие CSGModel/CSGOperation/CSGBrush,
ControlMesh и исходное окно с Place/Generate/Edit/Clip/Surfaces.

Это не полное восстановление исходного C++ и не проверенная эквивалентность
всех инструментов. UI существовал раньше; новое ядро подключено к его вызовам.

Две runtime-библиотеки:

- libRealtimeCSG[1_559].so — исходный Unity ABI, registry и запросы;
- librealtimecsg_recovered_geometry.so — геометрическое ядро и research scene ABI.

Проверено: Linux x86_64, Unity 2022.3.62f3, Built-in pipeline.
Windows/macOS open backend и новые версии Unity не проверены.
Оригинальные закрытые DLL/bundle сохранены в Plugins/Editor/External для
исследования; подготовщик Linux-проекта их исключает.

## Локальные артефакты

| Путь | Смысл |
| --- | --- |
| artifacts/OriginalEditor-Fixed | Последний изолированный проект проверки frontend |
| artifacts/OriginalEditor | Более ранний пользовательский проект, мог быть открыт в Unity |
| artifacts/OpenCSG-OriginalEditor.unitypackage | Последний переданный Linux-пакет, около 3.9 МБ |
| artifacts/OriginalEditor-Fixed/OpenCSG-OriginalEditor.unitypackage | Пакет, созданный экспортом smoke |
| artifacts/UnityPrototype | Ранний отдельный box-прототип, не основной frontend |
| artifacts/OpenCSG-Prototype.unitypackage | Пакет раннего прототипа; не смешивать с frontend |

В последнем полном smoke путь сцены —
Assets/OpenEditorOutput 3/OriginalEditor.unity. Всегда читать фактический
OriginalEditorScene.txt: последующие прогоны создают новый уникальный каталог.

Не усекать .so, загруженную открытым Unity. Сначала закрыть нужный проект.
prepare_original_editor.py проверяет Temp/UnityLockfile и marker проекта,
а native-файлы заменяет атомарно. Не удалять активный lock для обхода проверки.
После импорта новой native-библиотеки нужен полный перезапуск Unity.

## Проверки и их границы

- Последний полный Unity smoke: 124 проверенных условия, итоговый объём 10,
  отчёт artifacts/OriginalEditor-Fixed/OriginalEditorReport.json.
- Лог последнего цилиндрического прогона: artifacts/original-editor-cylinder.log.
- Обычная compat-сборка с Mono: 27 CTest прошли.
- ASan/UBSan, detect_leaks=0: 26 native CTest прошли.
- OpenGL RenderSmoke: 0 розовых пикселей, 31904 пикселя геометрии;
  OriginalEditorRender.png и OriginalEditorRenderReport.json в Fixed-проекте.
- ReloadSmoke проверял восстановление объёма 10 отдельным процессом на предыдущем
  прогоне. Старый ReloadReport не является проверкой каждого последующего пакета.

124 — счётчик условий, включая проверки выдачи мешей, не число независимых
функций. RenderReport создан на отдельном прогоне; перед утверждением
«текущий пакет проверен визуально» сверить даты и состав native-библиотек.
Не запускать весь набор снова только ради чтения документации.

Локальные build-каталоги, которые могут исчезнуть после очистки /tmp:

- /tmp/realtime-csg-recovery/frontend-build — RelWithDebInfo compat;
- /tmp/realtime-csg-recovery/frontend-sanitized — Debug ASan/UBSan;
- /tmp/realtime-csg-recovery/prototype-build — ранний отдельный прототип.

Команды воспроизведения — в docs/development.ru.md. Локальный Unity executable:
/home/angel/Unity/Hub/Editor/2022.3.62f3/Editor/Unity.
В этой среде запуск Unity требовал escalation из-за sandbox; не трактовать
ошибки окружения как геометрическую регрессию.

## Последние ошибки пользователя и исправления

1. Empty or invalid branch not yet supported при Generate.
   categorization.cpp теперь разрешает корректные пустые ветви и группы без
   additive children. Они возвращают пустоту. Пустой Intersect нельзя просто
   выкинуть из дерева: он удаляет накопленный объём.
2. Розовые Wall и другие штатные материалы.
   MaterialUtility.cs исправляет shader четырёх bundled ресурсов; Built-in
   использует Standard. Убрано преждевременное завершение SRP-миграции и
   постоянные Refresh/unload. Прозрачность Window принудительно не включается.
3. IndexOutOfRangeException в EditModePlace.HandleEvents, около старой строки 1798.
   Старый hoverOnTarget ссылался на прежний набор brushes. Добавлены ResetTool
   при смене selection/Undo и проверка границы brushControlIDs.
4. Assertion GetUndoManager().IsProcessing() / RegisterCreatedObjectUndo.
   GeneratorBase.UndoRedoPerformed устанавливает scoped undoReconciliation;
   создание preview и extruded update не регистрируют новые Undo-записи.
   Box Undo/Redo проверен. Изменение числа частей всех генераторов ещё не проверено;
   regenerated preview references могут потребовать дальнейшей работы.
5. brush polygon has a degenerate winding.
   Убрано ложное отклонение малой корректной площади; нормаль считается в double
   относительно вершины. Native regression: куб с ребром 1e-6, отказ collapse,
   восстановление. Истинные нулевые грани по-прежнему отклоняются.
   Точный единичный случай пользователя на сфере не был воспроизведён.
6. Цилиндр показывал веер к точке на краю.
   DecomposeStart выдавал ear-clipping triangles даже для выпуклого круга.
   Сейчас выпуклый контур возвращается целиком, в обоих направлениях обхода.
   Unity проверяет один cylinder brush, обе настройки caps, центр, объём и Cancel.
   Старые сохранённые brushes не мигрируют: цилиндр надо создать заново.

## Контракты, на которых уже ошибались

- Unity-compatible C ABI и новый research scene ABI — разные интерфейсы.
- Exported bool для исходного C# P/Invoke — int32_t BOOL 0/1, не C++ bool.
  Внутренние C++ методы могут возвращать bool.
- Большинство compat структур Pack=4; GeneratedMeshDescription Pack=8.
  SurfaceDescription 40, BrushMeshPolygon 68, GeneratedMeshDescription 48 байт.
- VertexChannelFlags: Position=0, Tangent=2, Normal=4, UV0=8, All=14.
- Матрицы column-major. Два UV-запроса принимают Matrix4x4 по значению;
  ConvertTextureToWorldCoord принимает указатель / managed ref.
- Halfedge.vertexIndex — конец ребра previous → current. При reflection
  недостаточно развернуть список: нужны previous endpoints и согласованные twins.
- Успешный UpdateAllTreeMeshes оставляет dirty, чтобы frontend прочитал результат;
  GenerateMeshDescriptions очищает его после успешной подготовки.
- При неудачной геометрии остаётся last-good snapshot; это может выглядеть
  как отставание render mesh от исходных контуров.
- Рабочая edge capacity должна быть кратна четырём (регрессия prism с 18 edges).
- Research scene ABI: версия 1, uint64 snapshot handle, 0 success,
  -1 invalid/unsupported, -2 capacity, -3 other. Не путать с compat bool.

## Известные ограничения

Flat normals, нет smoothing groups. WorldSpaceTexture compat-пути ограничена
tree/model coordinates. Outlines показывают исходные рёбра без полной видимости
после CSG; culled helpers не восстановлены полностью. Frustum проверяет исходные
brushes. Infinite/sync/offset геометрия вне проверенной совместимости.
Только ограниченный домен замкнутых выпуклых brushes; численные крайние случаи,
все Clip/Surfaces/Free-draw/stairs и все Undo-переходы не сертифицированы.

Фильтр численных sliver-треугольников в scene_export.cpp —
8 * float_epsilon * max_abs_coordinate * max_edge_length для модуля cross.
Очень тонкая геометрия далеко от начала координат может быть отброшена.
Исправление small-face normal не отменяет этот отдельный предел экспорта.

## Совместная работа команды: актуальный совет

Одна Assets/RealtimeCSG и общие C#/.meta, две Linux .so и оригинальная Windows
DLL/.meta в том же игровом репозитории. .so — Editor Linux x86_64,
DLL — Editor Windows x86_64. У оригинальной DLL.meta сейчас нет ограничения ОС:
его нужно задать и сохранить до командного использования.

Нельзя импортировать полную Windows-копию поверх нового frontend и молча
затереть C# исправления. Если пользователь первым коммитит OpenCSG, друг после
pull добавляет только отсутствующую DLL/.meta с правильным importer.
Если уже есть расходящиеся коммиты, сначала смотреть status/историю и делать
резервную копию; не повторять вслепую stash/pull/apply или ours/theirs.

Результат разных ядер на одной сцене пока не гарантирован. Проверить обмен
тестовой сценой туда и обратно; в перспективе собрать наше ядро под Windows.
Игровой репозиторий команды в этом чате не был открыт и проверен.

## Карта продолжения

Сначала прочитать:

1. docs/README.md — индекс.
2. docs/status.ru.md — матрица текущих возможностей.
3. docs/architecture.ru.md и docs/native-api.ru.md — контракты.
4. docs/development.ru.md — команды и проверки.
5. docs/troubleshooting.ru.md — известные симптомы.
6. docs/team-workflow.ru.md — Linux/Windows и Git в игровом проекте.

Основной код: native/recovered/plugin_registry.cpp, plugin_mesh.cpp,
plugin_queries.cpp, plugin_api.cpp, plugin_manager.h; затем scene_build.cpp,
scene_export.cpp и соответствующие recovered_* headers.
Регрессии: native/tests/plugin_api_tests.cpp и unity_original_editor_smoke.cs.
Исторические доказательства отдельных восстановленных проходов — docs/recovery/.

Ближайшие задачи не были выбраны пользователем окончательно: проверка общего
игрового проекта, открытый Windows-порт, расширение сценариев инструментов,
smoothing, WorldSpaceTexture и реальные артефакты. В новом чате продолжать с
конкретной целью пользователя, не выдавать перечисление за уже выполненную работу.

Инструменты графа codebase-memory в этой сессии отсутствовали; описание
архитектуры сверялось по исходникам. Не утверждать, что граф был проиндексирован.
Пользователь ранее разрешал более слабых субагентов ради экономии квоты.
