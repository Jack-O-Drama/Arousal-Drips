@echo off
call "C:\Program Files\Microsoft Visual Studio\18\Community\VC\Auxiliary\Build\vcvars64.bat"
if errorlevel 1 exit /b %errorlevel%
powershell.exe -NoProfile -ExecutionPolicy Bypass -File ArousalDrips\build.ps1 -Fallout4 "C:\Program Files (x86)\Steam\steamapps\common\Fallout 4" -Ninja "C:\Tools\Ninja\ninja.exe"
