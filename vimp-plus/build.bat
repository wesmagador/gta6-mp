@echo off
setlocal
cd /d "%~dp0"

set "ZIG=D:\Programas\Zip\zig.exe"
set "ZIG_GLOBAL_CACHE_DIR=%~dp0build\zig-global"
set "ZIG_LOCAL_CACHE_DIR=%~dp0build\zig-local"

if not exist build mkdir build

set "BUILD_WARN=0"

echo [1/2] Gerando ..\sdk\libViceHook.a...
"%ZIG%" dlltool -m i386:x86-64 -d ..\sdk\ViceHook.def -l ..\sdk\libViceHook.a -D ViceHook.dll
if errorlevel 1 exit /b 1

echo [2/2] Compilando build\ViMPPlus.asi...
"%ZIG%" c++ -target x86_64-windows-gnu -std=c++17 -O2 -shared -Wall -Wextra -Wno-unknown-pragmas src\vimp_plus.cpp ..\sdk\libViceHook.a -o build\ViMPPlus.asi -lws2_32 -luser32 -lkernel32 -ladvapi32
if errorlevel 1 exit /b 1
echo [OK] build\ViMPPlus.asi - legado, so para o VI:MP 0.1.0: nao use junto com o vimp.asi 0.3.9.

if "%BUILD_WARN%"=="1" (
    echo Build concluido com avisos ^(algum arquivo em uso foi ignorado^).
) else (
    echo Build concluido com sucesso!
)
exit /b 0
