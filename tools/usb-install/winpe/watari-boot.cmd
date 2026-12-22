@echo off
rem SPDX-License-Identifier: MIT
rem Every logon (elevated, visible): record the boot, read-only chkdsk. Only with C:\watari\bench-flow.txt (bench
rem builds): restart after the first desktop, shut down after the second. Off by default: a real disk stays on.
setlocal enabledelayedexpansion
title watari-boot
set N=0
if exist C:\watari\count.txt set /p N=<C:\watari\count.txt
set /a N+=1
>C:\watari\count.txt echo !N!
>>C:\watari\boots.txt echo boot !N! %date% %time%
2>nul >\\.\COM1 echo WATARI DESKTOP boot !N!
echo WATARI DESKTOP boot !N!
echo running chkdsk (read only)
chkdsk C: >C:\watari\chkdsk-!N!.txt 2>&1
set RC=!errorlevel!
>>C:\watari\boots.txt echo chkdsk !N! exit !RC!
type C:\watari\chkdsk-!N!.txt
echo.
echo WATARI boot !N! chkdsk exit code !RC!
fsutil fsinfo drivetype C:
wmic pagefile list 2>nul
reg query "HKLM\SYSTEM\CurrentControlSet\Control\Session Manager\Memory Management" /v ExistingPageFiles
ping -n 100 127.0.0.1 >nul
if not exist C:\watari\bench-flow.txt goto :eof
if !N!==1 shutdown /r /t 0
if !N!==2 shutdown /s /t 0
