@echo off
rem Run all tests of a build. Usage: tools\test.bat [msvc-debug | msvc-release]   (default msvc-debug)
rem Build first with tools\build.bat. Terminal: Command Prompt (cmd), not administrator.
setlocal
set "PRESET=%~1"
if "%PRESET%"=="" set "PRESET=msvc-debug"

call "%~dp0env.bat"
if errorlevel 1 goto :fail
cd /d "%~dp0.."

ctest --preset %PRESET%
if errorlevel 1 goto :fail

echo TESTS OK (%PRESET%)
exit /b 0

:fail
echo TESTS FAILED (%PRESET%)
exit /b 1
