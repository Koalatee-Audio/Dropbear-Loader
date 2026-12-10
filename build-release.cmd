@echo off
rem Debug and Release link into the same build\out directory. Remove the old
rem artifacts first so a stale Debug binary can never be packaged as a release.
cmake --preset windows-x64
if exist build\out rmdir /s /q build\out
cmake --build build --preset release
if errorlevel 1 exit /b 1
powershell -ExecutionPolicy Bypass -File scripts/package-installer.ps1
