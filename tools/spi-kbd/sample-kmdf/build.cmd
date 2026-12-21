@echo off
rem SPDX-License-Identifier: MIT
rem N-6: build the sample KMDF driver. Run from an EWDK build environment
rem (LaunchBuildEnv.cmd), from the source CD: <drive>:\build.cmd
set SRC=%~dp0
set DST=C:\watari\sample-kmdf
set LOG=C:\watari\build-log.txt
if not exist C:\watari mkdir C:\watari
if exist %DST% rmdir /s /q %DST%
mkdir %DST%
copy /y "%SRC%Driver.c" %DST%\ >nul
copy /y "%SRC%WatariSample.inf" %DST%\ >nul
copy /y "%SRC%WatariSample.vcxproj" %DST%\ >nul
cd /d %DST%
msbuild WatariSample.vcxproj /p:Configuration=Release /p:Platform=ARM64 /nologo /v:m > %LOG% 2>&1
set RC=%ERRORLEVEL%
echo msbuild exit code %RC% >> %LOG%
dir /s /b *.sys *.cat *.inf >> %LOG%
type %LOG%
if %RC%==0 (echo BUILD-RESULT: OK) else (echo BUILD-RESULT: FAIL)
