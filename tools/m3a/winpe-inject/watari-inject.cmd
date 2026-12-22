@echo off
rem SPDX-License-Identifier: MIT
rem Runs inside Windows PE on the bench: add the files of <CD>\payload to image 2 (Setup) of the RAM image's boot.wim with DISM.
rem The RAM image is the volume with \watari-inject.tag; the work disk is the only disk of @SCRATCHGB@ GB (both are VM image files).
setlocal enabledelayedexpansion
set "SRC=%~dp0"
set IMG=
for %%d in (C D E F G H I J K L M) do if exist %%d:\watari-inject.tag set IMG=%%d:
if not defined IMG goto :fail
set DISK=
>X:\dp.txt echo list disk
diskpart /s X:\dp.txt >X:\list.txt 2>&1
for /f "usebackq delims=" %%L in ("X:\list.txt") do (
  set "L=%%L"
  for /f "tokens=2" %%a in ("%%L") do if not "!L:@SCRATCHGB@ GB=!"=="!L!" set DISK=%%a
)
if not defined DISK goto :fail
>X:\dp.txt echo select disk %DISK%
>>X:\dp.txt echo clean
>>X:\dp.txt echo create partition primary
>>X:\dp.txt echo format quick fs=ntfs label=SCRATCH
>>X:\dp.txt echo assign letter=W
diskpart /s X:\dp.txt || goto :fail
mkdir W:\mount W:\scratch
copy /y %IMG%\sources\boot.wim W:\boot.wim || goto :fail
dism /English /Mount-Image /ImageFile:W:\boot.wim /Index:2 /MountDir:W:\mount /ScratchDir:W:\scratch
if !errorlevel! neq 0 goto :fail
xcopy "%SRC%payload\*" W:\mount\ /s /e /y /h /r /i || goto :fail
dism /English /Unmount-Image /MountDir:W:\mount /Commit /ScratchDir:W:\scratch
if !errorlevel! neq 0 goto :fail
dism /English /Export-Image /SourceImageFile:W:\boot.wim /SourceIndex:1 /DestinationImageFile:W:\new.wim /Compress:max /ScratchDir:W:\scratch
if !errorlevel! neq 0 goto :fail
dism /English /Export-Image /SourceImageFile:W:\boot.wim /SourceIndex:2 /DestinationImageFile:W:\new.wim /Compress:max /Bootable /ScratchDir:W:\scratch
if !errorlevel! neq 0 goto :fail
del /f %IMG%\sources\boot.wim
copy /y W:\new.wim %IMG%\sources\boot.wim || goto :fail
del /f %IMG%\watari-inject.tag
echo WATARI INJECT-OK >\\.\COM1
wpeutil shutdown
goto :eof
:fail
echo WATARI INJECT-FAIL >\\.\COM1
echo WATARI INJECT-FAIL
ping -n 120 127.0.0.1 >nul
wpeutil shutdown
