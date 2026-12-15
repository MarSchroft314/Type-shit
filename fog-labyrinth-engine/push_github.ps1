param(
    [string]$Message = ""
)

$ErrorActionPreference = "Stop"

$RepoRoot = "C:\Users\ASUS TUF\Type-shit-github"
$RepoEngine = Join-Path $RepoRoot "fog-labyrinth-engine"
$LocalDir = "C:\Users\ASUS TUF\fog-labyrinth-engine"

if (-not (Test-Path -LiteralPath (Join-Path $RepoRoot ".git"))) {
    throw "Git repository not found at $RepoRoot"
}

if (Test-Path -LiteralPath $LocalDir) {
    Write-Host "Syncing local edits from $LocalDir -> $RepoEngine (excluding calibration.json and local logs)..."
    & robocopy $LocalDir $RepoEngine /E /XF calibration.json CHAT_MESSAGES_BACKUP.md duel-results.json duel-log.txt duel-summary.txt *.log *.tmp /NFL /NDL /NJH /NJS | Out-Null
    if ($LASTEXITCODE -ge 8) {
        throw "robocopy failed with exit code $LASTEXITCODE"
    }
    $global:LASTEXITCODE = 0
}

Push-Location $RepoRoot
try {
    & git add -A
    if ($LASTEXITCODE -ne 0) {
        throw "git add failed with exit code $LASTEXITCODE"
    }

    & git diff --cached --quiet
    if ($LASTEXITCODE -eq 0) {
        Write-Host "Nothing new to commit — checking remote sync..."
        & git push origin main
        if ($LASTEXITCODE -ne 0) {
            throw "git push failed with exit code $LASTEXITCODE"
        }
    } else {
        $global:LASTEXITCODE = 0
        if (-not $Message) {
            $Message = "Update Fog Labyrinth Engine (" + (Get-Date -Format "yyyy-MM-dd HH:mm") + ")"
        }
        Write-Host "Committing: $Message"
        & git commit -m $Message
        if ($LASTEXITCODE -ne 0) {
            throw "git commit failed with exit code $LASTEXITCODE"
        }

        Write-Host "Pushing to origin/main..."
        & git push origin main
        if ($LASTEXITCODE -ne 0) {
            throw "git push failed with exit code $LASTEXITCODE"
        }
    }

    & git log -n 1 --oneline
} finally {
    Pop-Location
}
