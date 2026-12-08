@echo off
rem Сборка единого «Сервисного Центра Горизонт» и консольной утилиты восстановления.
chcp 65001 >nul
cd /d "%~dp0"
set "NOPAUSE="
set "RELEASE="
if /i "%~1"=="--ci" set "NOPAUSE=1"
rem CI creates distributable artifacts, so it must enforce the same embedded firmware catalog as a release.
if /i "%~1"=="--ci" set "RELEASE=1"
if /i "%~1"=="--release" set "RELEASE=1"
rem Выбор Питона: предпочитаем 3.13 (колёса под все зависимости есть),
rem иначе первый доступный через py, иначе bare python.
set "PYCMD="
py -3.13 --version >nul 2>&1 && set "PYCMD=py -3.13"
if not defined PYCMD ( py --version >nul 2>&1 && set "PYCMD=py" )
if not defined PYCMD set "PYCMD=python"
echo Python: %PYCMD%
echo [1/4] Установка зависимостей...
%PYCMD% -m pip install --upgrade -r requirements.txt || (echo PIP FAILED & if not defined NOPAUSE pause & exit /b 1)
if defined RELEASE (
  echo [RELEASE] Проверка и встраивание ZIP-пакетов прошивок...
  %PYCMD% build_service_center_release.py --packages-dir ..\\.. --catalog-dir firmware_catalog || (echo RELEASE CATALOG FAILED & if not defined NOPAUSE pause & exit /b 1)
)
echo [2/4] PyInstaller: единый «Сервисный Центр Горизонт»...
rem В приложение встроены прошивальщик, Map Studio и криптография P-256. PIL и poi_pack нужны
rem редактору карт; esptool stubs обязательны для записи ESP32-S3.
%PYCMD% -m PyInstaller --onefile --windowed --name HorizonServiceCenter --collect-data esptool --collect-all littlefs --collect-all PIL --collect-all cryptography --add-data "..\\..\\profiles;profiles" --add-data "..\\..\\tools\\flasher\\firmware_catalog;firmware_catalog" --paths .. --paths ..\build --clean flasher_gui.py || (echo BUILD SERVICE CENTER FAILED & if not defined NOPAUSE pause & exit /b 1)
echo [3/4] PyInstaller: консольная утилита восстановления...
%PYCMD% -m PyInstaller --onefile --console --name HorizonServiceCenter-CLI --collect-data esptool --collect-all littlefs --clean flasher.py || (echo BUILD CLI FAILED & if not defined NOPAUSE pause & exit /b 1)
echo [4/4] Готово:
dir dist\HorizonServiceCenter.exe dist\HorizonServiceCenter-CLI.exe
if not defined NOPAUSE pause
