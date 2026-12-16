@echo off
setlocal
call "C:\Program Files (x86)\Microsoft Visual Studio\2022\BuildTools\VC\Auxiliary\Build\vcvars64.bat" >nul
if errorlevel 1 (
    echo ERROR: Could not initialize VS2022 BuildTools x64 environment.
    exit /b 1
)

if not exist build mkdir build

echo [1/3] Generating ViceHook.lib from sdk\ViceHook.def...
lib /nologo /def:sdk\ViceHook.def /machine:x64 /out:build\ViceHook.lib
if errorlevel 1 exit /b 1

echo [2/3] Compiling ViceBenchmark.asi...
cl /nologo /std:c++17 /O2 /EHsc /MT /LD /W3 /DWIN32_LEAN_AND_MEAN /DNOMINMAX /D_CRT_SECURE_NO_WARNINGS ^
    /Isdk\inc /Isrc ^
    src\main.cpp src\dxgi_hook.cpp src\stats.cpp src\png_card.cpp src\config.cpp src\updater.cpp ^
    /Fe:build\ViceBenchmark.asi /Fo:build\ ^
    /link build\ViceHook.lib user32.lib dxgi.lib d3d12.lib winhttp.lib psapi.lib gdiplus.lib ole32.lib
if errorlevel 1 exit /b 1

echo [3/3] Installing ViceBenchmark.asi into VODKA\mods\...
copy /Y build\ViceBenchmark.asi "C:\Users\pete\AppData\Local\VODKA\mods\ViceBenchmark.asi" >nul
if errorlevel 1 exit /b 1

echo SUCCESS: Built and installed C:\Users\pete\AppData\Local\VODKA\mods\ViceBenchmark.asi
endlocal
