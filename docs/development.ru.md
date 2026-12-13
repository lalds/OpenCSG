# Сборка, проверки и выпуск пакета

Основной путь — совместимый backend и исходный редактор. Команды ниже
выполняются из корня репозитория на Linux x86_64.

## Зависимости

- CMake 3.16+, Ninja и компилятор C++17.
- Python 3.8+ для подготовщиков.
- Unity 2022.3.62f3 для воспроизведения проверенного окружения.
- mcs и mono — необязательный дополнительный managed smoke.
- Для исследовательских анализаторов — objdump и инструменты LLVM;
  конкретные команды описаны в документах recovery.

Системная установка зависимостей не является частью скриптов подготовки.
Проверка UI/render требует работающего графического сеанса Linux.

## Обычная сборка

    cmake -S native -B /tmp/opencsg-build -G Ninja \
      -DCMAKE_BUILD_TYPE=RelWithDebInfo \
      -DRCSG_BUILD_UNITY_COMPAT_PLUGIN=ON \
      -DBUILD_TESTING=ON
    cmake --build /tmp/opencsg-build -j 4
    ctest --test-dir /tmp/opencsg-build --output-on-failure

По умолчанию compat-опция выключена. Без неё собирается исследовательская
геометрическая библиотека, но не замена native-модуля исходного редактора.

Нужны обе библиотеки из build-каталога:
libRealtimeCSG[1_559].so и librealtimecsg_recovered_geometry.so.
Первая ищет вторую рядом через $ORIGIN. Не переносите только одну.

При установленном Mono текущая конфигурация включает 27 тестов. Без Mono
managed-тест пропускается; это нужно отличать от его успешного выполнения.
Узкий native regression можно запускать через CTest с фильтром:

    ctest --test-dir /tmp/opencsg-build -R plugin_api --output-on-failure

После изменения ядра выполняйте относящиеся к нему проверки и полный набор,
если изменение затрагивает общие геометрические проходы. Для правок только
документации достаточно ссылок, команд и проверки diff.

## ASan и UBSan

Используйте отдельный каталог:

    cmake -S native -B /tmp/opencsg-sanitized -G Ninja \
      -DCMAKE_BUILD_TYPE=Debug \
      -DRCSG_BUILD_UNITY_COMPAT_PLUGIN=ON \
      -DBUILD_TESTING=ON \
      -DCMAKE_CXX_FLAGS="-fsanitize=address,undefined -fno-omit-frame-pointer" \
      -DCMAKE_SHARED_LINKER_FLAGS="-fsanitize=address,undefined" \
      -DCMAKE_EXE_LINKER_FLAGS="-fsanitize=address,undefined"
    cmake --build /tmp/opencsg-sanitized -j 4
    ASAN_OPTIONS=detect_leaks=0 ctest --test-dir /tmp/opencsg-sanitized --output-on-failure

В такой конфигурации managed hosting намеренно исключён CMake. Последний
результат — 26 native тестов. Leak detection в этом результате отключён.
Санитайзированную библиотеку не подменяйте в рабочем Unity-проекте обычным
копированием: это отдельная конфигурация проверки native-кода.

## Отдельный проект для исходного редактора

    UNITY_EDITOR="/path/to/Unity/Editor/Unity"
    python3 tools/prepare_original_editor.py \
      --project artifacts/OriginalEditor \
      --build /tmp/opencsg-build \
      --unity "$UNITY_EDITOR"

Подготовщик:

- проверяет наличие обеих библиотек;
- создаёт marker .opencsg-original-editor и отказывается менять посторонний проект;
- отказывается обновлять проект с Temp/UnityLockfile;
- копирует исходный frontend, asmdef и Icons.zip;
- исключает оригинальные .dll и .bundle с их метаданными;
- добавляет smoke-script внутрь сборки frontend для доступа к internal API;
- записывает минимальный manifest встроенных модулей и ProjectVersion;
- атомарно заменяет native-файлы без усечения старого inode.

Этот скрипт не является установщиком для вашего игрового проекта. Он перезаписывает
manifest подготовленного проекта; передавать ему посторонний рабочий проект нельзя.

## Unity smoke и экспорт

    "$UNITY_EDITOR" -batchmode -force-glcore \
      -projectPath "$PWD/artifacts/OriginalEditor" \
      -executeMethod RealtimeCSG.Recovery.OriginalEditorSmoke.BatchSmoke \
      -logFile "$PWD/artifacts/original-editor.log"

Не добавляйте -quit: проверка ждёт editor updates и сама завершает процесс.
Подготовщик печатает вариант с -nographics. Он годится для части логики,
но не доказывает исправность шейдеров: открытие GUI в таком режиме может
породить сообщения об отсутствии графического устройства. Предпочтителен
полный прогон с графикой.

Результаты находятся в корне подготовленного проекта:

| Файл | Назначение |
| --- | --- |
| OriginalEditorReport.json | Версия Unity, число условий, итоговый объём, путь сцены |
| OriginalEditorScene.txt | Фактический путь сохранённой сцены |
| OpenCSG-OriginalEditor.unitypackage | Пакет для внешнего проекта |
| OriginalEditorReloadReport.json | Появляется после отдельного ReloadSmoke |
| OriginalEditorRenderReport.json | Появляется после отдельного RenderSmoke |
| OriginalEditorRender.png | Контрольное изображение |

Путь сцены создаётся уникальным. Не зашивайте номер OpenEditorOutput в новые
скрипты и не выдавайте старый отчёт за результат нового запуска.

Чтобы отдельно проверить повторное открытие, повторите команду Unity с
executeMethod RealtimeCSG.Recovery.OriginalEditorSmoke.ReloadSmoke.
Для рендера — с executeMethod RealtimeCSG.Recovery.OriginalEditorSmoke.RenderSmoke,
обязательно с графическим устройством. Запуски одного проекта идут последовательно.

Экспорт проверочного сценария настраивает обе Linux-библиотеки только для
Editor/Linux/x86_64 и исключает OriginalEditorSmoke.cs из пакета.
Не добавляйте smoke-script вручную во внешний игровой проект.

## Проверка содержимого пакета

Перед передачей пакета убедитесь, что он содержит обе актуальные .so,
общий frontend и .meta; старые закрытые .dll/.bundle и smoke-script
в Linux-пакет не входят. Unity package — gzip/tar-архив: элементы pathname
связывают каталог GUID с исходным путём, asset хранит содержимое файла.
Хеши native assets можно сравнить с build-каталогом.

В текущей локальной рабочей копии последний переданный пакет дополнительно
скопирован в artifacts/OpenCSG-OriginalEditor.unitypackage.
Подготовщик сам эту дополнительную копию не создаёт.

artifacts/ и .unitypackage исключены из Git. Для распространения публикуйте пакет
отдельным файлом Release; исходники и команды воспроизведения остаются в репозитории.
Не удаляйте игнорирование Library/Temp ради публикации тестового проекта.

## Исследование исходного бинарника

native_audit.py читает Windows DLL и объявления C#; macho_audit.py исследует
символы и код macOS Mach-O. Начните с их --help и профильных документов recovery.
Скрипты compare_* сопоставляют ограниченные восстановленные функции с оригиналом.

Часть oracle-скриптов исполняет выбранные байты оригинального x86_64 кода в
отдельном процессе и проверяет хеш исходного бинарника. Это не обычные CTest
и не запуск всего macOS-плагина на Linux. Не отключайте хеш-проверки и не
подменяйте ожидаемый бинарник без повторного анализа адресов и зависимостей.
Обычная сборка открытого ядра не требует выполнения oracle.

## Продолжение Windows-порта

Наличие веток MSVC в CMake не является подтверждением работающей DLL.
Нужно проверить имя файла и префикс, экспорты обеих библиотек, зависимости,
layout/BOOL/cdecl, импорт в Unity и тот же smoke-набор. Compat target сейчас
явно задаёт префикс lib и Linux RPATH, что нужно учесть при переносе.
До проверки не публикуйте Linux-пакет как универсальный.

Схема временной совместной работы с оригинальной Windows DLL:
[team-workflow.ru.md](team-workflow.ru.md).
