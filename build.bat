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

rem Bundle 7za.exe (used for auto ZIP packaging); it is gitignored and fetched into vendor\
if exist vendor\7za.exe (
  copy /y vendor\7za.exe build\7za.exe >nul
  echo Bundled 7za.exe into build\
) else (
  echo [warn] vendor\7za.exe not found - auto ZIP packaging will be unavailable
)

exit /b 0

:fail
echo Build failed.
exit /b 1
