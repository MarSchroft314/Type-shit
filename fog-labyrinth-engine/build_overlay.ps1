$ErrorActionPreference = "Stop"

$Root = Split-Path -Parent $MyInvocation.MyCommand.Path
$EngineDir = Join-Path $Root "engine"
$OverlayDir = Join-Path $Root "overlay"
$OutExe = Join-Path $OverlayDir "fog_overlay.exe"
$Src = Join-Path $OverlayDir "overlay_main.cpp"

$GppCandidates = @(
    "C:\msys64\mingw64\bin\g++.exe",
    "C:\msys64\ucrt64\bin\g++.exe",
    "C:\mingw64\bin\g++.exe"
)

$Gpp = $null
foreach ($c in $GppCandidates) {
    if (Test-Path -LiteralPath $c) {
        $Gpp = $c
        break
    }
}
if (-not $Gpp) {
    $cmd = Get-Command g++ -ErrorAction SilentlyContinue
    if ($cmd) { $Gpp = $cmd.Source }
}
if (-not $Gpp) {
    throw "Could not find MinGW g++.exe."
}

Write-Host "Compiling Fog Labyrinth Live Overlay using $Gpp ..."
$GppDir = Split-Path -Parent $Gpp
$OrigPath = $env:PATH
$env:PATH = "$GppDir;$OrigPath"
try {
    & $Gpp -std=c++20 -O3 -march=native -pthread -static -static-libgcc -static-libstdc++ -I $EngineDir -I $OverlayDir -o $OutExe $Src -lgdiplus -lgdi32 -luser32 -lole32
    if ($LASTEXITCODE -ne 0) {
        throw "Compilation failed with exit code $LASTEXITCODE"
    }
} finally {
    $env:PATH = $OrigPath
}

Write-Host "Built successfully: $OutExe"
