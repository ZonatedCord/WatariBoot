@echo off
rem SPDX-License-Identifier: MIT
rem K-13: build WatariSpiHid.sys in the EWDK build VM (docs/design/watari-spi-kbd/BUILD-ENV.md). First built 2026-12-21.
rem Run from an EWDK build environment (LaunchBuildEnv.cmd), from the source CD made by stage.sh: <drive>:\build.cmd
rem The CD has the repo layout: drivers\windows\WatariSpiHid, drivers\spi-hid\include, drivers\spi-hid\src.
set SRC=%~dp0
set DST=C:\watari\spihid-src
set LOG=C:\watari\build-spihid-log.txt
if not exist C:\watari mkdir C:\watari
if exist %DST% rmdir /s /q %DST%
mkdir %DST%
xcopy /e /i /y /q "%SRC%drivers" "%DST%\drivers" >nul
if errorlevel 1 (echo copy of the sources failed > %LOG% & type %LOG% & echo BUILD-RESULT: FAIL & exit /b 1)
cd /d %DST%\drivers\windows\WatariSpiHid
msbuild WatariSpiHid.vcxproj /p:Configuration=Release /p:Platform=ARM64 /nologo /v:m > %LOG% 2>&1
set RC=%ERRORLEVEL%
echo msbuild exit code %RC% >> %LOG%
dir /s /b *.sys *.cat *.inf >> %LOG%
type %LOG%
if %RC%==0 (echo BUILD-RESULT: OK) else (echo BUILD-RESULT: FAIL)
