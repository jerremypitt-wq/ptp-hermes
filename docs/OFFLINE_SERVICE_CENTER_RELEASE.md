> **Статус проверки на 2026-12-08:** настольное приложение уже содержит встроенный каталог прошивок и не предлагает выбрать произвольный ZIP в обычном сценарии. Однако репозиторий пока не содержит самих firmware ZIP (каталог пуст), поэтому собранный CI EXE является проверкой упаковки приложения, а не готовым установщиком Horizon OS. Чистая Windows-машина без сети и физическое ПДА пока не проверены.

# Offline Service Center and firmware distribution

## Цель выпуска

Пользователь скачивает один HorizonServiceCenter.exe, запускает его на Windows-ПК, подключает ПДА по USB, выбирает версию Horizon OS и устанавливает её. Во время запуска и установки приложение не вызывает pip, PlatformIO, Git, браузер, пакетные менеджеры и не загружает прошивку или библиотеки из интернета.

Выпускаемый EXE должен включать:
- интерфейс Service Center и встроенный Map Studio;
- встроенные профили Horizon/Hermes;
- каталог и ZIP-пакеты поддерживаемых прошивок 3.5″/5″;
- esptool, pyserial, LittleFS, Pillow, cryptography и необходимые ресурсы;
- ROM recovery CLI/компоненты, необходимые для восстановления.

## Текущее устройство каталога

- GUI получает пакеты только через firmware_catalog.load_catalog(); каталог валидирует схему, безопасное имя, наличие ZIP и SHA-256 перед тем, как показывать пакет.
- build_firmware_catalog.py валидирует ZIP через тот же ZipPackage, который используется установщиком, и строит manifest с панелью, версией и SHA-256.
- build_service_center_release.py ищет в корне репозитория germes-*.zip, проверяет полный набор и только затем заменяет каталог. Пустой или некорректный набор не может молча превратиться в release.
- build_exe.bat --release выполняет staging каталога перед PyInstaller. Обычный build_exe.bat --ci допускает пустой dev-каталог, чтобы CI мог проверить само приложение, но это не release-сборка.
- Frozen GUI self-test проверяет, что каталог и все его ZIP-файлы разрешаются только внутри PyInstaller _MEIPASS, а не рядом с EXE.
- В текущем репозитории tools/flasher/firmware_catalog/catalog.json пока пуст, ZIP-пакеты прошивок не закоммичены. Следовательно, release-сборка должна завершиться отказом, пока не подготовлены реальные проверенные образы.

## Воспроизводимый release-процесс

Сборка поддерживаемых панелей и ZIP-пакетов из корня репозитория:

```powershell
py -3.13 tools\build\build.py --all --package
```

После успешной сборки пакетов — из корня репозитория:

```powershell
tools\flasher\build_exe.bat --release
```

Результат — tools/flasher/dist/HorizonServiceCenter.exe. Рядом с ним не должны требоваться папки профилей, прошивок, Python, esptool или иные runtime-файлы.

## Безопасность и независимость

- Цель прошивки (board/panel) выбирается отдельно от игрового профиля.
- Профиль не должен менять radio protocol, аппаратные ограничения или разметку разделов.
- Обычное обновление сохраняет NVS/LittleFS и пользовательские данные. Полное стирание, изменение таблицы разделов и форматирование файловой системы — отдельные явно подтверждаемые операции.
- Пакет должен включать версию прошивки, panel target, chip, flash mode/size, адреса частей, SHA-256, source commit и совместимость протокола/профиля.
- Несовпадение панели — жёсткий запрет установки.
- 7″ остаётся исключённой из release-каталога до отдельной поддержки и аппаратной проверки.

## Что ещё не доказано

Успешная сборка PyInstaller и frozen self-test не доказывают, что EXE работает на чистом Windows-ПК без интернета. Перед выпуском необходимы:
1. реальные ZIP-пакеты 3.5″ и 5″, собранные из одного проверенного source commit;
2. успешный build_exe.bat --release и непустой каталог с валидными SHA-256;
3. установка и запуск EXE в чистой Windows VM с отключённой сетью, без Python и без соседних runtime-файлов;
4. проверка выбора версии/панели и preflight без записи;
5. фактическая прошивка поддерживаемого ПДА, проверка загрузки и сохранности NVS/LittleFS.

Не считать приложение автономным firmware installer до выполнения этих пунктов.


## Automated CI release path

The repository also contains .github/workflows/horizon-os-offline-release.yml. It builds the 3.5-inch and 5-inch firmware packages in separate Ubuntu matrix jobs, uploads them as explicitly CI-UNTESTED artifacts, downloads both into the Windows packaging job, builds the embedded SHA-256 catalog, runs desktop/Tk safety tests, packages the one-file EXE and runs the frozen GUI self-test. The resulting EXE artifact is a CI package, not hardware-verified firmware. This workflow is the preferred automated end-to-end packaging path; the local --release script is a fail-closed developer release path for already-built ZIP packages.

The workflow currently does not prove a clean offline Windows VM installation or physical PDA flashing. Those remain release acceptance tests.

The automated Windows release job now copies only the GUI and CLI EXEs into a fresh isolated temporary directory and runs both from that directory (GUI embedded-resource self-test and CLI port-list smoke). This catches accidental dependencies on sibling profiles, firmware folders, Python installations or build-tree files. It is not a full network-disabled VM test, which remains a separate release acceptance item.
