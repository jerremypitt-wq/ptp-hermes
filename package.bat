@echo off
setlocal
rem Ручная упаковка прошивки - ПО ОДНОМУ ZIP на каждую диагональ.
rem После build.bat этот шаг уже выполняется автоматически.
rem   package.bat            3.5" (по умолчанию, если HORIZON_ENV не задан)
rem   package.bat --panel 35  3.5"
rem   package.bat --all      обе активные панели (horizon-<версия>-35in/-50in)
rem Краткая форма с сохранением дополнительных аргументов: package.bat 35 --no-fs
rem Внутри ZIP лежит flash.json с полем "panel" - флешер покажет, под какой
rem экран пакет, чтобы образ 3.5" не залили на 7".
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
%PYCMD% tools\build\package.py %* || (echo: & echo УПАКОВКА НЕ УДАЛАСЬ & pause & exit /b 1)
echo: & echo ШАГ 2 ГОТОВ.
pause
exit /b 0
