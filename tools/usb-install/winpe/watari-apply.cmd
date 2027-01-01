@echo off
rem SPDX-License-Identifier: MIT
rem Runs inside Windows PE: format the prepared GPT disk, apply install.wim, bcdboot, first-boot answer file.
rem @DISKGUID@, @DISKGB@ and @COMPACT@ are filled in by usbimage.py.
setlocal enabledelayedexpansion
set "SRC=%~dp0"
set "LOG=X:\watari-apply.log"
set "GUID=@DISKGUID@"
call :say start

rem --- select the target: exactly one disk with our GPT GUID, the expected size, and no second disk
set MATCH=0
set DISK=
for %%n in (0 1 2 3 4 5 6 7) do (
  >X:\dp.txt echo select disk %%n
  >>X:\dp.txt echo uniqueid disk
  diskpart /s X:\dp.txt >X:\dp-%%n.txt 2>&1
  rem WinPE has no findstr: substring test in cmd itself (case-insensitive)
  for /f "usebackq delims=" %%L in ("X:\dp-%%n.txt") do (
    set "L=%%L"
    if not "!L:%GUID%=!"=="!L!" (
      set /a MATCH+=1
      set DISK=%%n
    )
  )
)
if not "%MATCH%"=="1" goto :badmatch
>X:\dp.txt echo list disk
diskpart /s X:\dp.txt >X:\list.txt 2>&1
if !errorlevel! neq 0 goto :fail_list
type X:\list.txt >>%LOG%
set SIZEOK=
rem the status column is localised and may be two words: match the disk number, then the size anywhere
for /f "usebackq delims=" %%L in ("X:\list.txt") do (
  set "L=%%L"
  for /f "tokens=2" %%a in ("%%L") do if "%%a"=="%DISK%" if not "!L:@DISKGB@ GB=!"=="!L!" set SIZEOK=1
)
if not defined SIZEOK goto :badsize
>X:\dp.txt echo select disk 1
diskpart /s X:\dp.txt >nul 2>&1 && goto :twodisks
call :say "target is disk %DISK%"

>X:\dp.txt echo select disk %DISK%
>>X:\dp.txt echo select partition 1
>>X:\dp.txt echo format quick fs=fat32 label=EFI
>>X:\dp.txt echo assign letter=S
>>X:\dp.txt echo select partition 3
>>X:\dp.txt echo format quick fs=ntfs label=Windows
>>X:\dp.txt echo assign letter=W
>>X:\dp.txt echo list partition
diskpart /s X:\dp.txt >X:\fmt.txt 2>&1
set RC=%errorlevel%
type X:\fmt.txt
type X:\fmt.txt >>%LOG%
if not "%RC%"=="0" goto :fail_format

set WIM=
for %%d in (C D E F G H I J K L M) do if exist %%d:\sources\install.wim set WIM=%%d:\sources\install.wim
if not defined WIM goto :fail_nowim
dism /English /Get-ImageInfo /ImageFile:%WIM% >X:\wim.txt 2>&1
rem "if errorlevel 1" lets negative exit codes (HRESULTs) through: compare with zero
if !errorlevel! neq 0 goto :fail_noindex
type X:\wim.txt >>%LOG%
set IDX=
set PRO=
for /f "usebackq tokens=1,2 delims=:" %%a in ("X:\wim.txt") do (
  if "%%a"=="Index " set IDX=%%b
  if "%%a"=="Name " if "%%b"==" Windows 11 Pro" set PRO=!IDX!
)
if not defined PRO goto :fail_noindex
set PRO=%PRO: =%
call :say "image index=%PRO% from %WIM%"
mkdir W:\scratch
dism /English /Apply-Image /ImageFile:%WIM% /Index:%PRO% /ApplyDir:W:\ /ScratchDir:W:\scratch @COMPACT@
if !errorlevel! neq 0 goto :fail_apply
rmdir /s /q W:\scratch
call :say "apply done"
bcdboot W:\Windows /s S: /f UEFI
if !errorlevel! neq 0 goto :fail_bcdboot
call :say "bcdboot done"
mkdir W:\Windows\Panther 2>nul
mkdir W:\watari
copy /y "%SRC%unattend.xml" W:\Windows\Panther\unattend.xml >>%LOG% || goto :fail_copy
copy /y "%SRC%watari-first.cmd" W:\watari\ >>%LOG% || goto :fail_copy
copy /y "%SRC%watari-boot.cmd" W:\watari\ >>%LOG% || goto :fail_copy
rem only a bench build (make-image.sh --bench-flow) carries the marker that lets watari-boot.cmd restart and shut down
if exist "%SRC%bench-flow.txt" copy /y "%SRC%bench-flow.txt" W:\watari\ >>%LOG% || goto :fail_copy
call :say "APPLY-OK"
copy /y %LOG% S:\watari-apply.log >nul
>S:\watari-apply-ok.txt echo index=%PRO%
ping -n 20 127.0.0.1 >nul
wpeutil shutdown
goto :eof

:badmatch
call :die "disks with our GUID: %MATCH%, want exactly 1"
goto :eof
:fail_list
call :die "diskpart list disk failed"
goto :eof
:badsize
call :die "disk %DISK% is not @DISKGB@ GB"
goto :eof
:twodisks
call :die "a second disk is present"
goto :eof
:fail_format
call :die "diskpart format failed"
goto :eof
:fail_nowim
call :die "install.wim not found"
goto :eof
:fail_noindex
call :die "Windows 11 Pro not found in install.wim"
goto :eof
:fail_apply
call :die "dism apply failed"
goto :eof
:fail_bcdboot
call :die "bcdboot failed"
goto :eof
:fail_copy
call :die "copy of the first-boot files failed"
goto :eof

:say
echo WATARI %~1
>>%LOG% echo WATARI %~1
2>nul >\\.\COM1 echo WATARI %~1
exit /b 0

:die
call :say "FAIL %~1"
if exist X:\list.txt type X:\list.txt
if exist S:\ copy /y %LOG% S:\watari-apply.log >nul
ping -n 90 127.0.0.1 >nul
wpeutil shutdown
exit /b 1
