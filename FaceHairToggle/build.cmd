@echo off
setlocal
for /f "usebackq delims=" %%I in (`"%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe" -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath`) do set "vs=%%I"
if not defined vs exit /b 1
call "%vs%\VC\Auxiliary\Build\vcvars64.bat" >nul || exit /b 1
pushd "%~dp0" || exit /b 1
if not exist build mkdir build
cl /nologo /std:c++17 /O2 /MT /W4 /WX /EHsc /LD FaceHairToggle.cpp /Fo:build\FaceHairToggle.obj /Fe:build\FaceHairToggle.dll /link user32.lib
set "rc=%errorlevel%"
popd
exit /b %rc%
