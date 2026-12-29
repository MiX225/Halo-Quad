@echo off
rem Builds build\WTSAPI32.dll (the proxy that goes next to MCC-Win64-Shipping.exe) and a small
rem self-test host. Needs the Visual Studio 2022 Build Tools with the "Desktop development with
rem C++" workload (MSVC x64 + Windows SDK); the installation is found through vswhere.
setlocal
set "VSWHERE=%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe"
if not exist "%VSWHERE%" goto novs
for /f "usebackq tokens=*" %%i in (`"%VSWHERE%" -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath`) do set "VSROOT=%%i"
if not defined VSROOT goto novs
set "VCVAR=%VSROOT%\VC\Auxiliary\Build\vcvarsall.bat"
if not exist "%VCVAR%" goto novs
call "%VCVAR%" x64 >nul
if errorlevel 1 goto novs
cd /d "%~dp0"
if not exist build mkdir build
if /i "%~1"=="solo" (
    if not exist build\solo mkdir build\solo
    cd build\solo
    cl /nologo /LD /MT /O2 /W4 /EHsc /DUNICODE /D_UNICODE /DHQ_SOLO_GFX ..\..\src\haloquad.cpp /link /OUT:WTSAPI32.dll /IMPLIB:wtsapi32.lib kernel32.lib user32.lib
    if errorlevel 1 exit /b 1
    cl /nologo /MD /O2 /W4 /EHsc ..\..\tools\selftest.cpp
    if errorlevel 1 exit /b 1
    exit /b 0
)
cl /nologo /LD /MT /O2 /W4 /EHsc /DUNICODE /D_UNICODE /Fo:build\ /Fd:build\vc140.pdb src\haloquad.cpp /link /OUT:build\WTSAPI32.dll /IMPLIB:build\wtsapi32.lib kernel32.lib user32.lib
if errorlevel 1 exit /b 1
cl /nologo /MT /O2 /W4 /EHsc /Fo:build\selftest.obj /Fe:build\selftest.exe tools\selftest.cpp
exit /b %errorlevel%
:novs
echo Visual Studio 2022 with the C++ build tools was not found (vswhere.exe or vcvarsall.bat missing).
exit /b 1
