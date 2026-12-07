@echo off
rem Sets up MSVC, CMake and Ninja for AccioDesk builds. Called by build.bat and test.bat.
rem Optional: set ACCIO_QT_DIR to your Qt kit (default C:\Qt\6.12.0\msvc2022_64).
if defined ACCIO_ENV_READY exit /b 0

set "ACCIO_VSWHERE=%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe"
if not exist "%ACCIO_VSWHERE%" (
    echo ERROR: vswhere.exe not found. Install Visual Studio 2022 or newer with the C++ desktop tools.
    exit /b 1
)
set "ACCIO_VS_DIR="
for /f "usebackq tokens=*" %%i in (`"%ACCIO_VSWHERE%" -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath`) do set "ACCIO_VS_DIR=%%i"
if not defined ACCIO_VS_DIR (
    echo ERROR: no Visual Studio with C++ tools found.
    exit /b 1
)

rem vcvars64 looks for vswhere.exe on PATH; add its folder so no error message appears.
set "PATH=%ProgramFiles(x86)%\Microsoft Visual Studio\Installer;%PATH%"
call "%ACCIO_VS_DIR%\VC\Auxiliary\Build\vcvars64.bat" >nul
if errorlevel 1 (
    echo ERROR: vcvars64.bat failed.
    exit /b 1
)

if not defined ACCIO_QT_DIR set "ACCIO_QT_DIR=C:\Qt\6.12.0\msvc2022_64"
if not exist "%ACCIO_QT_DIR%\lib\cmake\Qt6\Qt6Config.cmake" (
    echo ERROR: Qt not found at "%ACCIO_QT_DIR%". Set ACCIO_QT_DIR to your Qt MSVC 64-bit kit.
    exit /b 1
)

set "ACCIO_CMAKE_DIR=C:\Qt\Tools\CMake_64\bin"
if not exist "%ACCIO_CMAKE_DIR%\cmake.exe" set "ACCIO_CMAKE_DIR=%ACCIO_VS_DIR%\Common7\IDE\CommonExtensions\Microsoft\CMake\CMake\bin"
set "PATH=%ACCIO_CMAKE_DIR%;%ACCIO_VS_DIR%\Common7\IDE\CommonExtensions\Microsoft\CMake\Ninja;%PATH%"

set "ACCIO_ENV_READY=1"
exit /b 0
