@echo off
setlocal enabledelayedexpansion
cd /d "%~dp0"

where cl >nul 2>nul
if errorlevel 1 (
    set "VCVARS="
    if exist "E:\VSBuildTools\VC\Auxiliary\Build\vcvars64.bat" (
        set "VCVARS=E:\VSBuildTools\VC\Auxiliary\Build\vcvars64.bat"
    )
    if not defined VCVARS if exist "%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe" (
        for /f "usebackq tokens=*" %%i in (`"%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe" -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath`) do (
            if exist "%%i\VC\Auxiliary\Build\vcvars64.bat" set "VCVARS=%%i\VC\Auxiliary\Build\vcvars64.bat"
        )
    )
    if not defined VCVARS (
        echo ERROR: MSVC x64 toolchain not found.
        exit /b 1
    )
    call "!VCVARS!"
    if errorlevel 1 exit /b 1
)

if not exist build mkdir build
if not exist release mkdir release

echo [1/2] Compiling embedded standee resources (3 prints + flat normal + 3 3D meshes)...
rc /nologo /fo build\standee_resource.res src\standee_resource.rc
if errorlevel 1 exit /b 1

echo [2/2] Building standalone plugin: build\standee.asi...
cl /nologo /O2 /DNDEBUG /MT /EHsc /std:c++17 /W3 /DUNICODE /D_UNICODE /utf-8 ^
    src\standee_main.cpp ^
    build\standee_resource.res ^
    /LD /Fe:build\standee.asi /Fo:build\ ^
    /link user32.lib
if errorlevel 1 exit /b 1

copy /Y build\standee.asi release\standee.asi >nul
if errorlevel 1 exit /b 1
echo === BUILD SUCCESS: build\standee.asi (v1.3.0) ===
if /I "%~1"=="test" (
    cl /nologo /O2 /MT /EHsc /std:c++17 /W3 /DUNICODE /D_UNICODE /utf-8 ^
        tools\check.cpp /Fo:build\check.obj /Fe:build\check.exe /link user32.lib
    if errorlevel 1 exit /b 1
    build\check.exe %2
    if errorlevel 1 exit /b 1
)
endlocal
