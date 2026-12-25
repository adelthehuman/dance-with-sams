param(
    [string]$MingwBin = "",
    [switch]$RunTests,
    [switch]$Package
)

$ErrorActionPreference = "Stop"
$winDir = Split-Path -Parent $MyInvocation.MyCommand.Path
$outDir = Join-Path $winDir "build"
New-Item -ItemType Directory -Force -Path $outDir | Out-Null

if ($MingwBin -ne "") {
    $env:PATH = "$MingwBin;$env:PATH"
}

$gxx = (Get-Command g++ -ErrorAction Stop).Source
$windres = (Get-Command windres -ErrorAction Stop).Source
Write-Host "Using compiler: $gxx"

# Compile Windows resources (icon, embedded PNGs, manifest, version info)
$resObj = Join-Path $outDir "app_res.o"
& $windres -I (Join-Path $winDir "res") (Join-Path $winDir "res\app.rc") -O coff -o $resObj
if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }

# Build DanceWithSams.exe (standalone, statically linked runtime)
$exePath = Join-Path $outDir "DanceWithSams.exe"
$sources = @(
    (Join-Path $winDir "src\core\game.cpp"),
    (Join-Path $winDir "src\render\renderer.cpp"),
    (Join-Path $winDir "src\ui\audio.cpp"),
    (Join-Path $winDir "src\ui\input.cpp"),
    (Join-Path $winDir "src\ui\model.cpp"),
    (Join-Path $winDir "src\ui\hud.cpp"),
    (Join-Path $winDir "src\ui\main.cpp"),
    $resObj
)
$flags = @(
    "-std=c++20", "-O2", "-D_WIN32_WINNT=0x0A00", "-municode", "-mwindows",
    "-static", "-static-libgcc", "-static-libstdc++",
    "-Wall", "-Wextra", "-Wno-missing-field-initializers"
)
$libs = @(
    "-ld3d11", "-ldxgi", "-ld3dcompiler",
    "-ld2d1", "-ldwrite", "-lwindowscodecs",
    "-lwinmm", "-ldwmapi", "-lole32", "-lshell32", "-luuid"
)

Write-Host "Building $exePath..."
& $gxx @flags @sources -o $exePath @libs
if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }
Write-Host "Built $exePath ($((Get-Item $exePath).Length) bytes)"

if ($RunTests) {
    $testExe = Join-Path $outDir "simtest.exe"
    Write-Host "Building $testExe..."
    & $gxx -std=c++20 -O2 -static -static-libgcc -static-libstdc++ `
        (Join-Path $winDir "src\core\game.cpp") `
        (Join-Path $winDir "tests\main.cpp") `
        -o $testExe -lpthread
    if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }
    Write-Host "Running simulation test suite..."
    & $testExe
    if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }
}

if ($Package) {
    $zipPath = Join-Path $outDir "DanceWithSams-Windows-x64.zip"
    if (Test-Path $zipPath) { Remove-Item $zipPath -Force }
    $ProgressPreference = "SilentlyContinue"
    Compress-Archive -Path $exePath -DestinationPath $zipPath
    Write-Host "Packaged $zipPath ($((Get-Item $zipPath).Length) bytes)"
}
