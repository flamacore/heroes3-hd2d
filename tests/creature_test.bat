@echo off
setlocal
cd /d "%~dp0.."
for /f "usebackq tokens=*" %%i in (`"%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe" -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath`) do set "VS=%%i"
call "%VS%\VC\Auxiliary\Build\vcvars32.bat" >nul || exit /b 1
if not exist build\test mkdir build\test
cl /nologo /std:c++17 /EHsc /O2 /MP /MT /Isrc /Ivendor\include /Fobuild\test\ tests\creature_test.cpp src\creature_motion.cpp src\config.cpp src\art.cpp /Fe:build\test\creature_test.exe /link vendor\lib\glew32s.lib opengl32.lib user32.lib gdi32.lib || exit /b 1
build\test\creature_test.exe
