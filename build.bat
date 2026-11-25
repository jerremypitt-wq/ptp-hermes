@echo off
setlocal
rem Сборка прошивки Гермеса и автоматическая упаковка в ZIP.
rem
rem Три РАЗНЫЕ прошивки под три диагонали - образы не взаимозаменяемы:
rem   build.bat                меню: 3.5", 5.0", 7.0" или все три
rem   build.bat --panel 35     3.5" (480x320, SPI)
rem   build.bat --panel 50     5.0" (800x480, RGB)
rem   build.bat --panel 70     7.0" (800x480, RGB)
rem   build.bat --all          все три подряд (один прогон)
rem Краткая форма: build.bat 35 --no-fs (остальные параметры сохраняются).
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
rem --choose спрашивает, только если панель не задана аргументами.
rem --package упаковывает именно выбранные панели после успешной сборки.
%PYCMD% tools\build\build.py --choose --package %* || (echo: & echo СБОРКА ИЛИ УПАКОВКА НЕ УДАЛАСЬ & pause & exit /b 1)
pause
exit /b 0
