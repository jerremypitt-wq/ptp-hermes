@echo off
rem Шаг 1 из 2: сборка прошивки Гермеса.
rem
rem Три РАЗНЫЕ прошивки под три диагонали - образы не взаимозаменяемы:
rem   build.bat            7.0" (по умолчанию, командирский комплект)
rem   build.bat --panel 35  3.5" (480x320, SPI)
rem   build.bat --panel 50  5.0" (800x480, RGB)
rem   build.bat --all       все три подряд (один прогон)
rem Краткая форма без слова --panel тоже работает: build.bat 35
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
%PYCMD% tools\build\build.py %ARGS% || (echo: & echo СБОРКА НЕ УДАЛАСЬ & pause & exit /b 1)
echo: & echo ШАГ 1 ГОТОВ. Дальше: package.bat %ARGS%
pause
