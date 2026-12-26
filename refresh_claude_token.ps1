# Keep the Claude Code OAuth token fresh so the bridge never shows ccStale (STALE on the eInk).
# The bridge only reads ~/.claude/.credentials.json and never refreshes the token itself;
# Claude Code refreshes it only when the CLI runs. This script runs the CLI when the token is
# about to expire (run by the "AIToken Claude Token Refresh" scheduled task, every 30 min).
#   Install:   powershell -ExecutionPolicy Bypass -File refresh_claude_token.ps1 -Install
#   Uninstall: powershell -ExecutionPolicy Bypass -File refresh_claude_token.ps1 -Uninstall
#   Run once:  powershell -ExecutionPolicy Bypass -File refresh_claude_token.ps1 [-Force]
param([switch]$Install, [switch]$Uninstall, [switch]$Force)

$TaskName = 'AIToken Claude Token Refresh'
$LogFile = Join-Path $PSScriptRoot 'refresh_claude_token.log'
$ClaudeDir = if ($env:CLAUDE_CONFIG_DIR) { $env:CLAUDE_CONFIG_DIR } else { Join-Path $env:USERPROFILE '.claude' }
$CredsFile = Join-Path $ClaudeDir '.credentials.json'
$RefreshWithinMin = 90 # refresh when the token expires within this many minutes (or already expired)

if ($Uninstall) {
    Unregister-ScheduledTask -TaskName $TaskName -Confirm:$false -ErrorAction SilentlyContinue
    Write-Host "Removed scheduled task '$TaskName'."
    return
}

if ($Install) {
    $vbs = Join-Path $PSScriptRoot 'refresh_claude_token_hidden.vbs'
    $action = New-ScheduledTaskAction -Execute 'wscript.exe' -Argument "`"$vbs`"" -WorkingDirectory $PSScriptRoot
    $every = New-ScheduledTaskTrigger -Once -At (Get-Date).Date -RepetitionInterval (New-TimeSpan -Minutes 30)
    $logon = New-ScheduledTaskTrigger -AtLogOn -User "$env:USERDOMAIN\$env:USERNAME"
    $settings = New-ScheduledTaskSettingsSet -AllowStartIfOnBatteries -DontStopIfGoingOnBatteries `
        -StartWhenAvailable -MultipleInstances IgnoreNew -ExecutionTimeLimit (New-TimeSpan -Minutes 10)
    $principal = New-ScheduledTaskPrincipal -UserId "$env:USERDOMAIN\$env:USERNAME" -LogonType Interactive -RunLevel Limited
    Register-ScheduledTask -TaskName $TaskName -Action $action -Trigger @($every, $logon) `
        -Settings $settings -Principal $principal -Force | Out-Null
    Write-Host "Registered scheduled task '$TaskName' (every 30 min + at logon, hidden)."
    return
}

function Write-Log([string]$msg) {
    $line = "[$(Get-Date -Format 'yyyy-MM-dd HH:mm:ss')] $msg"
    Add-Content -LiteralPath $LogFile -Value $line -Encoding utf8
    # keep the log small
    $all = Get-Content -LiteralPath $LogFile -ErrorAction SilentlyContinue
    if ($all.Count -gt 500) { $all | Select-Object -Last 300 | Set-Content -LiteralPath $LogFile -Encoding utf8 }
}

function Get-TokenExpiry {
    try {
        $c = (Get-Content -Raw -LiteralPath $CredsFile | ConvertFrom-Json).claudeAiOauth
        if ($c -and $c.expiresAt) { return [DateTimeOffset]::FromUnixTimeMilliseconds([int64]$c.expiresAt).LocalDateTime }
    } catch {}
    return $null
}

# The CLI is bundled with the IDE extension, whose folder name changes on every update:
# pick the newest claude.exe found, or one on PATH.
function Find-Claude {
    $cands = @()
    $onPath = Get-Command claude -ErrorAction SilentlyContinue
    if ($onPath) { $cands += Get-Item $onPath.Source }
    foreach ($root in @("$env:USERPROFILE\.antigravity\extensions", "$env:USERPROFILE\.vscode\extensions", "$env:USERPROFILE\.cursor\extensions")) {
        if (Test-Path $root) {
            $cands += Get-ChildItem -Path $root -Directory -Filter 'anthropic.claude-code-*' -ErrorAction SilentlyContinue |
                ForEach-Object { Get-Item (Join-Path $_.FullName 'resources\native-binary\claude.exe') -ErrorAction SilentlyContinue }
        }
    }
    foreach ($p in @("$env:USERPROFILE\.local\bin\claude.exe")) { if (Test-Path $p) { $cands += Get-Item $p } }
    return ($cands | Where-Object { $_ } | Sort-Object LastWriteTime -Descending | Select-Object -First 1).FullName
}

$before = Get-TokenExpiry
if (-not $before) { Write-Log 'No credentials / expiresAt found - not logged in? Skipping.'; return }
$minsLeft = [int](($before - (Get-Date)).TotalMinutes)
if (-not $Force -and $minsLeft -gt $RefreshWithinMin) { return } # still fresh: do nothing, no log noise

$claude = Find-Claude
if (-not $claude) { Write-Log 'claude.exe not found - cannot refresh.'; return }

# run from TEMP so no project CLAUDE.md / settings are picked up
Push-Location $env:TEMP
try {
    # 1) free: auth status (may refresh an expiring token)
    & $claude auth status *> $null
    $after = Get-TokenExpiry
    if ($after -gt $before) {
        Write-Log "Refreshed via 'auth status' ($minsLeft min left) -> expires $after"
        return
    }
    # 2) fallback: one tiny Haiku prompt (uses a very small amount of quota)
    & $claude -p 'Reply with OK' --model haiku *> $null
    $after = Get-TokenExpiry
    if ($after -gt $before) {
        Write-Log "Refreshed via 'claude -p' ($minsLeft min left) -> expires $after"
    } else {
        Write-Log "Refresh FAILED ($minsLeft min left, expiry still $after). Run claude and log in again."
    }
} finally {
    Pop-Location
}
