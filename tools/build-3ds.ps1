# Builds the whole tree for the 3DS on Windows, through the root CMakeLists.txt,
# into build\n3ds. Needs devkitPro with devkitARM, libctru, citro3d and CMake.
#
#   tools\build-3ds.ps1
#       two tests with made-up pictures: colors (material_setups.3dsx) and
#       the whole renderer (graphics_test.3dsx)
#   tools\build-3ds.ps1 -Decomp C:\path\to\Pokemon-XD-Decomp
#       those, and pokemon_xd.3dsx: the game's files from that checkout with the
#       port. Needs Python 3 too. The checkout is only read. The program is for
#       its player alone: it isn't to be passed on.
param([string]$Decomp = $env:XD_DECOMP)
$ErrorActionPreference = 'Stop'
$root = Split-Path $PSScriptRoot -Parent
$tools = 'C:\devkitPro'
if ($env:DEVKITPRO -and (Test-Path "$env:DEVKITPRO\msys2")) { $tools = $env:DEVKITPRO }
$env:DEVKITPRO = '/opt/devkitpro'
$env:DEVKITARM = '/opt/devkitpro/devkitARM'
$env:MSYSTEM = 'MSYS'
$env:XD_ROOT = $root
$programs = 'material_setups', 'graphics_test'
$game = ''
if ($Decomp) {
    if (-not (Test-Path "$Decomp\configure.py")) { throw "This is not a checkout of the decompilation: $Decomp" }
    $env:XD_DECOMP = (Resolve-Path $Decomp).ProviderPath
    # The one in WindowsApps only opens the store, so each is asked for its place.
    $env:XD_PYTHON = ''
    foreach ($try in @(@('py', '-3'), @('python'), @('python3'))) {
        if (-not (Get-Command $try[0] -ErrorAction SilentlyContinue)) { continue }
        $words = @($try | Select-Object -Skip 1) + @('-c', 'import sys; print(sys.executable if sys.version_info >= (3, 8) else str())')
        $ErrorActionPreference = 'Continue'
        $place = & $try[0] @words 2>$null | Select-Object -Last 1
        $ErrorActionPreference = 'Stop'
        if ($LASTEXITCODE -eq 0 -and $place -and (Test-Path $place)) { $env:XD_PYTHON = $place; break }
    }
    if (-not $env:XD_PYTHON) { throw 'Python 3.8 or newer was not found. It is needed to build the game.' }
    $env:PYTHONUTF8 = '1'
    $game = '-DXD_DECOMP="$(cygpath -u "$XD_DECOMP")" -DPython3_EXECUTABLE="$(cygpath -u "$XD_PYTHON")" '
    $programs += 'pokemon_xd'
}
$steps = 'set -e; cd "$(cygpath -u "$XD_ROOT")"; rm -rf build/n3ds; ' +
    'cmake -S . -B build/n3ds -G "Unix Makefiles" -DCMAKE_BUILD_TYPE=Release ' + $game +
    '-DCMAKE_TOOLCHAIN_FILE=/opt/devkitpro/cmake/3DS.cmake; cmake --build build/n3ds --parallel "$(nproc)"'
& "$tools\msys2\usr\bin\bash.exe" -lc $steps.Replace('"', '\"')
if ($LASTEXITCODE -ne 0) { throw "The 3DS build failed with exit code $LASTEXITCODE" }
Get-Item ($programs | ForEach-Object { "$root\build\n3ds\$_.3dsx" }) | ForEach-Object { "Built $($_.FullName), $($_.Length) bytes" }
