@echo off
rem Шаг 2 из 2: ZIP-пакет прошивки - ПО ОДНОМУ на каждую диагональ.
rem   package.bat            7.0" (по умолчанию)
rem   package.bat --panel 35  3.5"
rem   package.bat --all      все собранные панели (germes-<версия>-35in/-50in/-70in)
rem Краткая форма: package.bat 35
rem Внутри ZIP лежит flash.json с полем "panel" - флешер покажет, под какой
rem экран пакет, чтобы образ 3.5" не залили на 7".
set "ARGS=%*"
if "%~1"=="35" set "ARGS=--panel 35"
if "%~1"=="50" set "ARGS=--panel 50"
if "%~1"=="70" set "ARGS=--panel 70"
chcp 65001 >nul
cd /d "%~dp0"
set "PYCMD="
py -3.13 --version >nul 2>&1 && set "PYCMD=py -3.13"
if not defined PYCMD ( py --version >nul 2>&1 && set "PYCMD=py" )
if not defined PYCMD (
  echo Не найден Python через py-launcher ^(нужен 3.10-3.14, лучше 3.13^).
  echo Скачай "Windows installer (64-bit)" с https://www.python.org/downloads/ и повтори.
  pause & exit /b 1
)
%PYCMD% tools\build\package.py %ARGS% || (echo: & echo УПАКОВКА НЕ УДАЛАСЬ & pause & exit /b 1)
echo: & echo ШАГ 2 ГОТОВ.
pause
