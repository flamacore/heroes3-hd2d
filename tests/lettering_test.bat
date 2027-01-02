@echo off
setlocal
cd /d "%~dp0.."
for /f "usebackq tokens=*" %%i in (`"%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe" -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath`) do set "VS=%%i"
call "%VS%\VC\Auxiliary\Build\vcvars32.bat" >nul || exit /b 1
if not exist build\test mkdir build\test
cl /nologo /std:c++17 /EHsc /O2 /MT /wd4244 /wd4267 /wd4305 /Isrc /Ivendor\include /Ivendor\include\imgui /Fobuild\test\ tests\lettering_test.cpp /Fe:build\test\lettering_test.exe /link build\imgui.obj build\imgui_draw.obj build\imgui_tables.obj build\imgui_widgets.obj user32.lib || exit /b 1
build\test\lettering_test.exe
