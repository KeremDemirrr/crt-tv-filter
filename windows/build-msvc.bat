@echo off
rem Visual Studio 2019/2022 "x64 Native Tools Command Prompt" içinden çalıştır
setlocal
cd /d %~dp0
if not exist build mkdir build
rc /nologo /fo build\crt.res crt.rc || exit /b 1
cl /nologo /std:c++17 /utf-8 /O2 /EHsc /DUNICODE /D_UNICODE /DWIN32_LEAN_AND_MEAN /DNOMINMAX /D_WIN32_WINNT=0x0A00 /DWINVER=0x0A00 ^
  src\main.cpp src\overlay.cpp src\cursor.cpp src\magcapture.cpp src\settings_ui.cpp build\crt.res ^
  /Fobuild\ /Febuild\CRT.exe ^
  /link /SUBSYSTEM:WINDOWS /MANIFEST:NO d3d11.lib dxgi.lib dcomp.lib d3dcompiler.lib comctl32.lib shell32.lib wtsapi32.lib user32.lib gdi32.lib ole32.lib winmm.lib || exit /b 1
echo.
echo Hazir: build\CRT.exe
