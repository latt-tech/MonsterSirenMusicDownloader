@echo off
setlocal
cd /d "%~dp0"

rem Output only to build directory; never delete or modify dist.
if not exist build mkdir build

windres -O coff -I src -i src\resources.rc -o build\resources.o
if errorlevel 1 goto :fail

set COMMON_FLAGS=-std=c++17 -O2 -static -mwindows -municode -DUNICODE -D_UNICODE -Wall -Wextra
set COMMON_LIBS=-lwinhttp -lcomctl32 -lole32 -luuid -lgdiplus -lgdi32

echo [1/2] Building MonsterSirenDownloader.exe ...
clang++ %COMMON_FLAGS% src\main.cpp src\ui.cpp src\common.cpp src\metadata.cpp src\downloader.cpp src\crash.cpp build\resources.o %COMMON_LIBS% -o build\MonsterSirenDownloader.exe
if errorlevel 1 goto :fail

echo [2/2] Building CrashRpt.exe ...
clang++ %COMMON_FLAGS% src\crash_main.cpp src\ui.cpp src\common.cpp src\crash.cpp build\resources.o %COMMON_LIBS% -o build\CrashRpt.exe
if errorlevel 1 goto :fail

echo Build succeeded. Output: %cd%\build
exit /b 0

:fail
echo Build failed.
exit /b 1
