@echo off
setlocal
cd /d "%~dp0.."
for /f "usebackq tokens=*" %%i in (`"%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe" -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath`) do set "VS=%%i"
call "%VS%\VC\Auxiliary\Build\vcvars32.bat" >nul || exit /b 1
if not exist build\test mkdir build\test
cl /nologo /std:c++17 /EHsc /O2 /MT /W3 /Isrc /Fobuild\test\ tests\config_test.cpp src\config.cpp /Fe:build\test\config_test.exe /link user32.lib || exit /b 1
build\test\config_test.exe
