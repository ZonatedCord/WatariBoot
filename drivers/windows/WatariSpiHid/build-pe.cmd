@echo off
rem SPDX-License-Identifier: MIT
rem Build and test-sign WatariSpiHid without msbuild and without a Windows login: run it from a command prompt of
rem Windows PE / Setup (Shift+F10), with the EWDK CD, the source CD made by stage.sh and a FAT32 output disk that holds
rem the file watari-out.tag. All tools used are the native ARM64 ones of the EWDK. If the output disk also holds a BCD
rem store named bcd, testsigning is turned on in it (the copy for the Setup image).
rem Result: <out>\pkg (sys, two inf, cat, cer), <out>\build.log (last line BUILD-RESULT: OK or FAIL).
setlocal enabledelayedexpansion
set SRC=%~dp0
set EW=
set OUT=
for %%d in (C D E F G H I J K L) do (
  if exist %%d:\LaunchBuildEnv.cmd set EW=%%d:
  if exist %%d:\watari-out.tag set OUT=%%d:
)
if "%EW%"=="" (echo no EWDK CD found & exit /b 2)
if "%OUT%"=="" (echo no output disk with watari-out.tag & exit /b 2)
set KIT=%EW%\Program Files\Windows Kits\10
set SDK=10.0.28000.0
set VC=%EW%\Program Files\Microsoft Visual Studio\18\BuildTools\VC\Tools\MSVC\14.51.36231
set BIN=%KIT%\bin\%SDK%\arm64
set PATH=%VC%\bin\Hostarm64\arm64;%BIN%;%PATH%
set INCLUDE=%KIT%\Include\%SDK%\km;%KIT%\Include\%SDK%\km\crt;%KIT%\Include\%SDK%\shared;%KIT%\Include\wdf\kmdf\1.33;%VC%\include
set LIB=%KIT%\Lib\%SDK%\km\arm64;%KIT%\Lib\wdf\kmdf\arm64\1.33
set W=X:\watari-build
if not exist %W% mkdir %W%
if not exist %OUT%\pkg mkdir %OUT%\pkg
set LOG=%OUT%\build.log
echo build of %DATE% %TIME%, EWDK %EW%, output %OUT% > %LOG%
cd /d %W%
set L=%SRC%drivers\spi-hid\src
set G=%SRC%drivers\windows\WatariSpiHid
cl /nologo /c /kernel /O2 /GS /Gy /GF /W3 /std:c11 /wd4005 /wd4083 ^
  /D_ARM64_ /DARM64 /D_WIN64 /DWINNT=1 /D_WIN32_WINNT=0x0A00 /DNTDDI_VERSION=0x0A00000C /DKMDF_VERSION_MAJOR=1 /DKMDF_VERSION_MINOR=33 ^
  "/I%G%" "/I%SRC%drivers\spi-hid\include" ^
  "%G%\Driver.c" "%G%\Hw.c" "%G%\Acpi.c" "%G%\Vhf.c" "%G%\wshdrv_glue.c" ^
  "%L%\core_disc.c" "%L%\core_input.c" "%L%\core_msg.c" "%L%\core_tables.c" "%L%\core_wire.c" "%L%\ctrl.c" ^
  "%L%\ctrl_regmap.c" "%L%\hid_desc.c" "%L%\hid_kbd.c" "%L%\pin.c" "%L%\pin_map.c" >> %LOG% 2>&1
if errorlevel 1 goto fail
link /nologo /DRIVER /SUBSYSTEM:NATIVE,10.00 /ENTRY:FxDriverEntry /NODEFAULTLIB /RELEASE /OPT:REF /OPT:ICF /MACHINE:ARM64 ^
  /OUT:WatariSpiHid.sys *.obj ntoskrnl.lib hal.lib wmilib.lib ntstrsafe.lib libcntpr.lib bufferoverflowfastfailk.lib ^
  wdfdriverentry.lib wdfldr.lib vhfkm.lib >> %LOG% 2>&1
if errorlevel 1 goto fail
copy /y "%G%\WatariSpiHid.inf" %W%\WatariSpiHid.inf >nul
if errorlevel 1 goto fail
stampinf -f WatariSpiHid.inf -d * -v 1.0.0.1 -a arm64 -k 1.33 >> %LOG% 2>&1
if errorlevel 1 goto fail
copy /y "%G%\WatariVhfChild.inf" %W%\WatariVhfChild.inf >nul
if errorlevel 1 goto fail
stampinf -f WatariVhfChild.inf -d * -v 1.0.0.1 -a arm64 >> %LOG% 2>&1
if errorlevel 1 goto fail
(
  echo [CatalogHeader]
  echo Name=watarispihid.cat
  echo ResultDir=.
  echo PublicVersion=1
  echo CatalogVersion=2
  echo HashAlgorithms=SHA256
  echo CATATTR1=0x10010001:OSAttr:2:10.0
  echo [CatalogFiles]
  echo ^<hash^>WatariSpiHid.sys=WatariSpiHid.sys
  echo ^<hash^>WatariSpiHid.inf=WatariSpiHid.inf
  echo ^<hash^>WatariVhfChild.inf=WatariVhfChild.inf
) > pkg.cdf
rem a throw-away test certificate: its private key lives only in this PE session, which keeps nothing
makecert -r -pe -ss My -n "CN=Watari Boot test" -eku 1.3.6.1.5.5.7.3.3 -a sha256 -len 2048 WatariSpiHid.cer >> %LOG% 2>&1
if errorlevel 1 goto fail
signtool sign /fd sha256 /s My /n "Watari Boot test" WatariSpiHid.sys >> %LOG% 2>&1
if errorlevel 1 goto fail
makecat -v pkg.cdf >> %LOG% 2>&1
if errorlevel 1 goto fail
signtool sign /fd sha256 /s My /n "Watari Boot test" watarispihid.cat >> %LOG% 2>&1
if errorlevel 1 goto fail
rem the whole package or nothing: every file copied (verified write) and of the same, non-zero size on the output disk
for %%f in (WatariSpiHid.sys WatariSpiHid.inf WatariVhfChild.inf watarispihid.cat WatariSpiHid.cer) do (
  call :put %%f
  if errorlevel 1 goto fail
)
if exist %OUT%\bcd (
  bcdedit /store %OUT%\bcd /set {default} testsigning on >> %LOG% 2>&1
  if errorlevel 1 goto fail
  bcdedit /store %OUT%\bcd /enum all >> %LOG% 2>&1
)
echo BUILD-RESULT: OK >> %LOG%
type %LOG%
exit /b 0
:fail
echo BUILD-RESULT: FAIL >> %LOG%
type %LOG%
exit /b 1

:put
copy /v /y /b %1 %OUT%\pkg\%1 >> %LOG% 2>&1
if errorlevel 1 (echo copy of %1 failed >> %LOG% & exit /b 1)
set SRCSIZE=
set DSTSIZE=
for %%a in (%1) do set SRCSIZE=%%~za
for %%a in (%OUT%\pkg\%1) do set DSTSIZE=%%~za
if "%SRCSIZE%"=="0" (echo %1 is empty >> %LOG% & exit /b 1)
if not "%SRCSIZE%"=="%DSTSIZE%" (echo %1 differs in size on the output disk >> %LOG% & exit /b 1)
exit /b 0
