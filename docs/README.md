# Документация OpenCSG

Актуальный пользовательский путь — исходный C# редактор с открытым Linux backend.
Ранний box-прототип и исторические исследования описаны отдельно.

## Начать здесь

| Задача | Документ |
| --- | --- |
| Продолжить работу в новом чате | [HANDOFF.ru.md](../HANDOFF.ru.md) |
| Узнать текущее состояние и ограничения | [status.ru.md](status.ru.md) |
| Собрать, проверить и экспортировать пакет | [development.ru.md](development.ru.md) |
| Освоить инструменты редактора | [editor-guide.ru.md](editor-guide.ru.md) |
| Подключить исходный frontend в Unity | [original-editor.ru.md](original-editor.ru.md) |
| Настроить общий проект Linux/Windows | [team-workflow.ru.md](team-workflow.ru.md) |
| Разобрать ошибку Console или артефакт | [troubleshooting.ru.md](troubleshooting.ru.md) |
| Понять задержки при перемещении | [performance.ru.md](performance.ru.md) |
| Понять компоненты и поток данных | [architecture.ru.md](architecture.ru.md) |
| Проверить C ABI, структуры и функции | [native-api.ru.md](native-api.ru.md) |

README в корне содержит краткий путь установки. Числа проверок относятся
к определённым прогонам; свежие отчёты имеют приоритет над копией числа в тексте.
Готовые проекты и отчёты из artifacts не входят в clone репозитория.

## История интеграции

- [native-recovery.ru.md](native-recovery.ru.md) — хронология восстановления
  и результаты сопоставления с оригинальным бинарником.
- [open-kernel-plan.ru.md](open-kernel-plan.ru.md) — первичный аудит исходного
  upstream и ранний план; его список отсутствующих возможностей исторический.
- [prototype.ru.md](prototype.ru.md) — отдельный RecoveryModel/RecoveryBrush
  прототип. Не импортировать вместе с исходным frontend.

## Геометрическое ядро и доказательства поведения

Эти страницы фиксируют ограниченные функции и отдельные этапы исследования.
Старые числа тестов и утверждения «ещё не подключено к редактору» относятся
к описываемому этапу, если не оговорено другое. Текущий статус — status.ru.md.

| Тема | Документы |
| --- | --- |
| Расстояния и классификация | [plane-classification](recovery/plane-classification.ru.md), [categorization](recovery/categorization.ru.md) |
| Разрезание полигонов | [splitting](recovery/splitting.ru.md), [triangle-splitting](recovery/triangle-splitting.ru.md) |
| Объёмный CSG | [convex-csg](recovery/convex-csg.ru.md) |
| Подготовка и экспорт | [convex-mesh-preparation](recovery/convex-mesh-preparation.ru.md), [mesh-creation](recovery/mesh-creation.ru.md) |
| Триангуляция | [triangulation](recovery/triangulation.ru.md), [concave-triangulation](recovery/concave-triangulation.ru.md), [swizzle](recovery/swizzle.ru.md) |
| Очистка и объединение | [mesh-cleanup](recovery/mesh-cleanup.ru.md), [merge-brush-pair](recovery/merge-brush-pair.ru.md), [merge-brush-indices](recovery/merge-brush-indices.ru.md) |
| Удаление промежуточных вершин | [plane-vertex-removal](recovery/plane-vertex-removal.ru.md), [plane-vertex-pass](recovery/plane-vertex-pass.ru.md) |
| Второй проход оптимизации | [two-surface-candidates](recovery/two-surface-candidates.ru.md), [two-surface-pass](recovery/two-surface-pass.ru.md) |
| Поиск зазоров | [gap-intervals](recovery/gap-intervals.ru.md), [gap-neighbors](recovery/gap-neighbors.ru.md), [gap-dispatch](recovery/gap-dispatch.ru.md) |
| Связи и рёбра brushes | [brush-edges](recovery/brush-edges.ru.md), [connections](recovery/connections.ru.md), [brush-edge-cleanup](recovery/brush-edge-cleanup.ru.md) |
| Устранение зазоров | [fix-gap-group](recovery/fix-gap-group.ru.md), [convex-gap-repair](recovery/convex-gap-repair.ru.md) |
| Отдельный research bridge | [scene-bridge](recovery/scene-bridge.ru.md), [foundation-bridge](recovery/foundation-bridge.ru.md) |

Каждая исследовательская страница уточняет, какая часть алгоритма восстановлена,
какие данные принимает и чем проверялась. Не переносите утверждение о совпадении
одной функции на весь плагин или все возможные входы.

## Поддержка документации

При изменении ABI обновляйте native-api и исходный заголовок; при изменении
сценариев — status и developer guide; при исправлении пользовательского сбоя —
troubleshooting. После нового полного прогона обновляйте отчётные числа вместе
с версией Unity, датой и областью проверки. Для передачи новому агенту обновляйте
HANDOFF и отдельно отмечайте незакоммиченные изменения.
