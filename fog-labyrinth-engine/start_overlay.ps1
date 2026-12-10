$ErrorActionPreference = "Stop"

$Root = Split-Path -Parent $MyInvocation.MyCommand.Path
$OverlayExe = Join-Path $Root "overlay\fog_overlay.exe"
$BuildScript = Join-Path $Root "build_overlay.ps1"

if (-not (Test-Path -LiteralPath $OverlayExe)) {
    Write-Host "fog_overlay.exe not found — building first..."
    & powershell -ExecutionPolicy Bypass -File $BuildScript
}

Write-Host "Launching Fog Labyrinth Live Overlay..."
Write-Host "Hotkeys: F9=Calibrate 4 Corners | F8=Pause | F7/Shift+F7=Pathways | F6/Shift+F6=Analyze/Threat | F5=Reset | F4=Debug Grid | F10=Exit"
Start-Process -FilePath $OverlayExe
