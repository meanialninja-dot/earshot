$ErrorActionPreference = "Stop"

$exePath = Join-Path $PSScriptRoot "Earshot.exe"
if (-not (Test-Path -LiteralPath $exePath)) {
    Write-Host "[ERROR] Could not locate Earshot.exe in:" -ForegroundColor Red
    Write-Host "        $PSScriptRoot" -ForegroundColor Yellow
    Write-Host "Place this script in the same folder as Earshot.exe and try again." -ForegroundColor Yellow
    exit 1
}

$desktopPath = [Environment]::GetFolderPath("Desktop")
if ([string]::IsNullOrWhiteSpace($desktopPath) -or -not (Test-Path -LiteralPath $desktopPath)) {
    $desktopPath = Join-Path $env:USERPROFILE "Desktop"
}

$shortcutPath = Join-Path $desktopPath "Earshot.lnk"

$wshShell = New-Object -ComObject WScript.Shell
$shortcut = $wshShell.CreateShortcut($shortcutPath)
$shortcut.TargetPath = $exePath
$shortcut.WorkingDirectory = $PSScriptRoot
$shortcut.IconLocation = "$exePath,0"
$shortcut.Description = "Earshot v1.0 - Native Windows Gaming Audio Mixer"
$shortcut.Save()

Write-Host "[OK] Desktop shortcut created:" -ForegroundColor Green
Write-Host "     $shortcutPath" -ForegroundColor Cyan
Write-Host "     Target: $exePath" -ForegroundColor Gray
exit 0
