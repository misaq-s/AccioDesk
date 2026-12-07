@echo off
rem Configure and build. Usage: tools\build.bat [msvc-debug | msvc-release]   (default msvc-debug)
rem Terminal: Command Prompt (cmd), not administrator. Output: build-agent\<preset>\
setlocal
set "PRESET=%~1"
if "%PRESET%"=="" set "PRESET=msvc-debug"

call "%~dp0env.bat"
if errorlevel 1 goto :fail
cd /d "%~dp0.."

cmake --preset %PRESET%
if errorlevel 1 goto :fail
cmake --build --preset %PRESET%
if errorlevel 1 goto :fail

echo BUILD OK (%PRESET%)
exit /b 0

:fail
echo BUILD FAILED (%PRESET%)
exit /b 1
