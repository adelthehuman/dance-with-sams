param(
    [string]$JavaHome = "",
    [string]$AndroidHome = "",
    [string]$GradleBin = ""
)

$ErrorActionPreference = "Stop"
$androidDir = Split-Path -Parent $MyInvocation.MyCommand.Path

if ($JavaHome -ne "") { $env:JAVA_HOME = $JavaHome; $env:PATH = "$JavaHome\bin;$env:PATH" }
if ($AndroidHome -ne "") { $env:ANDROID_HOME = $AndroidHome; $env:ANDROID_SDK_ROOT = $AndroidHome }

$gradleCmd = if ($GradleBin -ne "") { Join-Path $GradleBin "gradle.bat" } else { (Get-Command gradle -ErrorAction Stop).Source }

Push-Location $androidDir
try {
    & $gradleCmd assembleRelease --no-daemon
    if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }
    $apkSrc = Join-Path $androidDir "app\build\outputs\apk\release\app-release.apk"
    $outDir = Join-Path $androidDir "build"
    New-Item -ItemType Directory -Force -Path $outDir | Out-Null
    $apkDst = Join-Path $outDir "DanceWithSams-Android.apk"
    Copy-Item -Force $apkSrc $apkDst
    Write-Host "Built $apkDst ($((Get-Item $apkDst).Length) bytes)"
} finally {
    Pop-Location
}
