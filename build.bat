@echo off
setlocal
cd /d "%~dp0"

set "VCPKG_ROOT=C:\tmp\vcpkg"
set "PREFIX=%VCPKG_ROOT%\installed\x64-windows"

if not exist "%PREFIX%\include\GL\glew.h" (
    echo ERRO: glew.h nao encontrado.
    goto erro
)

if exist build-msvc rmdir /s /q build-msvc

cmake -S . -B build-msvc ^
    -G "Visual Studio 17 2022" ^
    -A x64 ^
    "-DCMAKE_TOOLCHAIN_FILE=%VCPKG_ROOT%/scripts/buildsystems/vcpkg.cmake" ^
    "-DVCPKG_INSTALLED_DIR=%VCPKG_ROOT%/installed" ^
    -DVCPKG_TARGET_TRIPLET=x64-windows ^
    -DVCPKG_MANIFEST_MODE=OFF ^
    -DVCPKG_MANIFEST_INSTALL=OFF ^
    "-DCMAKE_PREFIX_PATH=%PREFIX%" ^
    "-DCMAKE_IGNORE_PREFIX_PATH=C:/msys64/mingw64;C:/msys64/ucrt64" ^
    "-DCMAKE_VS_GLOBALS=VcpkgEnableManifest=false"

if errorlevel 1 goto erro

cmake --build build-msvc --config Release --parallel 6

if errorlevel 1 goto erro

echo.
echo COMPILACAO CONCLUIDA
pause
exit /b 0

:erro
echo.
echo FALHA NA COMPILACAO
pause
exit /b 1
