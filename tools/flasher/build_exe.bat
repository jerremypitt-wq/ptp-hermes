@echo off
rem Build the standalone Horizon Service Center and recovery CLI.
rem Firmware catalog generation is a separate release step. CI must prepare and
rem validate the catalog from completed firmware artifacts before calling this.
chcp 65001 >nul
cd /d "%~dp0"
set "NOPAUSE="
set "RELEASE="
if /i "%~1"=="--ci" set "NOPAUSE=1"
if /i "%~1"=="--release" set "RELEASE=1"

rem Prefer Python 3.13, then the active Python launcher, then python on PATH.
set "PYCMD="
py -3.13 --version >nul 2>&1
if not errorlevel 1 set "PYCMD=py -3.13"
if defined PYCMD goto python_selected
py --version >nul 2>&1
if not errorlevel 1 set "PYCMD=py"
if defined PYCMD goto python_selected
set "PYCMD=python"
:python_selected
echo Python: %PYCMD%

echo [1/4] Installing build dependencies...
%PYCMD% -m pip install --upgrade -r requirements.txt
if errorlevel 1 goto failed

if not defined RELEASE goto catalog_ready
echo [RELEASE] Validating and embedding firmware packages...
%PYCMD% build_service_center_release.py --packages-dir ..\.. --catalog-dir firmware_catalog
if errorlevel 1 goto failed

:catalog_ready
echo [2/4] Building standalone Service Center...
%PYCMD% -m PyInstaller --onefile --windowed --name HorizonServiceCenter --collect-data esptool --collect-all littlefs --collect-all PIL --collect-all cryptography --add-data "..\..\profiles;profiles" --add-data "..\..\tools\flasher\firmware_catalog;firmware_catalog" --paths .. --paths ..\build --clean flasher_gui.py
if errorlevel 1 goto failed

echo [3/4] Building recovery CLI...
%PYCMD% -m PyInstaller --onefile --console --name HorizonServiceCenter-CLI --collect-data esptool --collect-all littlefs --clean flasher.py
if errorlevel 1 goto failed

echo [4/4] Build complete:
dir dist\HorizonServiceCenter.exe
if errorlevel 1 goto failed
dir dist\HorizonServiceCenter-CLI.exe
if errorlevel 1 goto failed
if not defined NOPAUSE pause
exit /b 0

:failed
echo BUILD FAILED with exit code %ERRORLEVEL%
if not defined NOPAUSE pause
exit /b 1
