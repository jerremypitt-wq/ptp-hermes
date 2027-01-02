@echo off
setlocal
rem Сборка прошивки Горизонта и автоматическая упаковка в ZIP.
rem
rem Две активные прошивки под тестируемые диагонали:
rem   build.bat                меню: 3.5", 5.0" или обе
rem   build.bat --panel 35     3.5" (480x320, SPI)
rem   build.bat --panel 50     5.0" (800x480, RGB)
rem   build.bat --all          3.5" и 5.0" подряд
rem 7.0" временно отключена до появления тестового устройства.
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
