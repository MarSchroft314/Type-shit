$ErrorActionPreference = "Stop"

$Root = Split-Path -Parent $MyInvocation.MyCommand.Path
$EngineExe = Join-Path $Root "engine\engine.exe"
$BuildScript = Join-Path $Root "build.ps1"
$ServerScript = Join-Path $Root "server\server.mjs"

if (-not (Test-Path -LiteralPath $EngineExe)) {
    Write-Host "engine.exe not found — building first..."
    & powershell -ExecutionPolicy Bypass -File $BuildScript
}

$Port = if ($env:PORT) { $env:PORT } else { "8765" }
$Url = "http://127.0.0.1:$Port"

Write-Host "Starting Fog Labyrinth Engine at $Url ..."
Start-Job -ScriptBlock {
    param($u)
    Start-Sleep -Milliseconds 800
    Start-Process $u
} -ArgumentList $Url | Out-Null

& node $ServerScript
