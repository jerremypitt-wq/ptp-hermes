@echo off
rem Сборка GermesFlasher, GermesMapEditor и CLI в одиночные .exe на домашнем ПК.
chcp 65001 >nul
cd /d "%~dp0"
set "NOPAUSE="
if /i "%~1"=="--ci" set "NOPAUSE=1"
rem Выбор Питона: предпочитаем 3.13 (колёса под все зависимости есть),
rem иначе первый доступный через py, иначе bare python.
set "PYCMD="
py -3.13 --version >nul 2>&1 && set "PYCMD=py -3.13"
if not defined PYCMD ( py --version >nul 2>&1 && set "PYCMD=py" )
if not defined PYCMD set "PYCMD=python"
echo Python: %PYCMD%
echo [1/5] Установка зависимостей...
%PYCMD% -m pip install --upgrade -r requirements.txt || (echo PIP FAILED & if not defined NOPAUSE pause & exit /b 1)
echo [2/5] PyInstaller: оконный GermesFlasher (продукт для покупателя)...
rem --collect-data esptool обязателен: в .exe должны попасть stub-загрузчики
rem (esptool/targets/stub_flasher/*.json), без них запись невозможна.
%PYCMD% -m PyInstaller --onefile --windowed --name GermesFlasher --collect-data esptool --collect-all littlefs --clean flasher_gui.py || (echo BUILD GUI FAILED & if not defined NOPAUSE pause & exit /b 1)
echo [3/5] PyInstaller: консольный GermesFlasher-CLI...
%PYCMD% -m PyInstaller --onefile --console --name GermesFlasher-CLI --collect-data esptool --collect-all littlefs --clean flasher.py || (echo BUILD CLI FAILED & if not defined NOPAUSE pause & exit /b 1)
echo [4/5] PyInstaller: отдельный GermesMapEditor...
%PYCMD% -m PyInstaller --onefile --windowed --name GermesMapEditor --collect-data esptool --collect-all littlefs --collect-all PIL --paths ..\build --clean map_editor_app.py || (echo BUILD EDITOR FAILED & if not defined NOPAUSE pause & exit /b 1)
echo [5/5] Готово:
dir dist\\GermesFlasher.exe dist\\GermesFlasher-CLI.exe dist\\GermesMapEditor.exe
if not defined NOPAUSE pause
