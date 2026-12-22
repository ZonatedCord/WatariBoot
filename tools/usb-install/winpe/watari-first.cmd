@echo off
rem SPDX-License-Identifier: MIT
rem First logon (elevated): never sleep, never turn the display off, no device encryption; then run
rem watari-boot.cmd at this and every later logon.
powercfg /h off
powercfg /change monitor-timeout-ac 0
powercfg /change standby-timeout-ac 0
powercfg /change disk-timeout-ac 0
reg add HKLM\SYSTEM\CurrentControlSet\Control\BitLocker /v PreventDeviceEncryption /t REG_DWORD /d 1 /f
schtasks /create /tn watari-boot /tr C:\watari\watari-boot.cmd /sc onlogon /rl highest /f
schtasks /run /tn watari-boot
