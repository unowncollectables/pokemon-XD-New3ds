# Builds the whole tree for the 3DS on Windows, through the root CMakeLists.txt,
# into build\n3ds. Needs devkitPro with devkitARM, libctru, citro3d and CMake.
# The 3DS programs so far are two tests with made-up pictures: colors (material_setups.3dsx) and
# the whole renderer (graphics_test.3dsx).
$ErrorActionPreference = 'Stop'
$root = Split-Path $PSScriptRoot -Parent
$tools = 'C:\devkitPro'
if ($env:DEVKITPRO -and (Test-Path "$env:DEVKITPRO\msys2")) { $tools = $env:DEVKITPRO }
$env:DEVKITPRO = '/opt/devkitpro'
$env:DEVKITARM = '/opt/devkitpro/devkitARM'
$env:MSYSTEM = 'MSYS'
$env:XD_ROOT = $root
$steps = 'set -e; cd "$(cygpath -u "$XD_ROOT")"; rm -rf build/n3ds; ' +
    'cmake -S . -B build/n3ds -G "Unix Makefiles" -DCMAKE_BUILD_TYPE=Release ' +
    '-DCMAKE_TOOLCHAIN_FILE=/opt/devkitpro/cmake/3DS.cmake; cmake --build build/n3ds --parallel'
& "$tools\msys2\usr\bin\bash.exe" -lc $steps.Replace('"', '\"')
if ($LASTEXITCODE -ne 0) { throw "The 3DS build failed with exit code $LASTEXITCODE" }
Get-Item "$root\build\n3ds\material_setups.3dsx", "$root\build\n3ds\graphics_test.3dsx" | ForEach-Object { "Built $($_.FullName), $($_.Length) bytes" }
