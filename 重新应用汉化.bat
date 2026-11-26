@echo off
chcp 65001 >nul
cd /d "%~dp0"
echo 1/2 写入资源文件汉化...
python apply_assets.py
echo 2/2 写入 DLL 汉化...
ilstr.exe patch "..\_汉化备份_原版文件\Managed\Assembly-CSharp.dll" dll_patch.tsv "..\A11_Data\Managed\Assembly-CSharp.dll"
echo 完成。
pause
