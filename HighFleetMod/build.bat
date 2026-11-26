@echo off
rem Requires: python -m pip install ziglang
cd /d "%~dp0"
if not exist build mkdir build
python -m ziglang cc -target x86_64-windows-gnu -O2 -shared -s -Wall -Wno-misleading-indentation -o build\winmm.dll src\mod.c src\winmm.def || exit /b 1
echo Built build\winmm.dll
echo Install: copy build\winmm.dll and HighFleetMod.ini next to Highfleet.exe
