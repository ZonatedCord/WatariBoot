@echo off
rem SPDX-License-Identifier: MIT
rem Diagnostic shell of the RAM image (no input needed): which disks and volumes does Windows PE see? Stays on screen.
wpeinit
>X:\dp.txt echo list disk
>>X:\dp.txt echo list volume
diskpart /s X:\dp.txt >X:\dp.out 2>&1
cls
type X:\dp.out
for %%d in (C D E F G H I J K L M) do if exist %%d:\sources\boot.wim echo WATARI IMAGE-VOLUME %%d:
echo WATARI DIAG-END
2>nul >\\.\COM1 type X:\dp.out
2>nul >\\.\COM1 echo WATARI DIAG-END
ping -n 3600 127.0.0.1 >nul
