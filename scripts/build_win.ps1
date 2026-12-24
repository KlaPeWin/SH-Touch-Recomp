param(
    [string]$BuildDir = "build-win",
    [switch]$UseRecompiled,
    [switch]$RunTests,
    [string]$RomPath = "C:\emulation\roms\arcade\sharrier.zip",
    [string]$BuildType = "RelWithDebInfo"
)

$ErrorActionPreference = "Stop"

$mingwBin = "C:\msys64\mingw64\bin"
$cmakeExe = "C:\Program Files (x86)\Microsoft Visual Studio\2022\BuildTools\Common7\IDE\CommonExtensions\Microsoft\CMake\CMake\bin\cmake.exe"
$ninjaExe = "C:\Program Files (x86)\Microsoft Visual Studio\2022\BuildTools\Common7\IDE\CommonExtensions\Microsoft\CMake\Ninja\ninja.exe"

$env:PATH = "$mingwBin;$env:PATH"
$root = Split-Path -Parent $PSScriptRoot
$outDir = Join-Path $root $BuildDir

$recompFlag = if ($UseRecompiled) { "ON" } else { "OFF" }

& $cmakeExe -S $root -B $outDir -G Ninja `
    "-DCMAKE_MAKE_PROGRAM=$ninjaExe" `
    "-DCMAKE_C_COMPILER=$mingwBin\gcc.exe" `
    "-DCMAKE_CXX_COMPILER=$mingwBin\g++.exe" `
    "-DCMAKE_PREFIX_PATH=C:/msys64/mingw64" `
    "-DZLIB_INCLUDE_DIR=C:/msys64/mingw64/include" `
    "-DZLIB_LIBRARY=C:/msys64/mingw64/lib/libz.dll.a" `
    "-DCMAKE_BUILD_TYPE=$BuildType" `
    "-DSH_USE_RECOMPILED=$recompFlag"
if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }

& $cmakeExe --build $outDir
if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }

if ($RunTests) {
    $env:SH_TEST_ROM = $RomPath
    $testExe = Join-Path $outDir "sh_tests.exe"
    & $testExe
    if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }
}
