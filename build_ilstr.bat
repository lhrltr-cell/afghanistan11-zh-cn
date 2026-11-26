@echo off
cd /d "%~dp0"
if not exist dl mkdir dl
powershell -NoProfile -Command "Invoke-WebRequest https://www.nuget.org/api/v2/package/dnlib/3.6.0 -OutFile dl\dnlib.zip -UseBasicParsing; Expand-Archive dl\dnlib.zip dl\dnlib -Force"
copy /y dl\dnlib\lib
et45\dnlib.dll . >nul
%WINDIR%\Microsoft.NET\Framework644.0.30319\csc.exe -nologo -r:dnlib.dll -out:ilstr.exe ilstr.cs
echo done.
