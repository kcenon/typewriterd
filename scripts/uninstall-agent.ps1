param(
    [string]$InstallDir = ""
)

$ErrorActionPreference = "Stop"

if ([string]::IsNullOrWhiteSpace($InstallDir)) {
    $InstallDir = Join-Path $env:LOCALAPPDATA "Programs\TypewriterDaemon"
}

$CtlPath = Join-Path $InstallDir "typewriterctl.exe"
if (Test-Path $CtlPath) {
    & $CtlPath shutdown 2>$null | Out-Null
    Start-Sleep -Milliseconds 300
}

$RunKey = "HKCU:\Software\Microsoft\Windows\CurrentVersion\Run"
if (Test-Path $RunKey) {
    Remove-ItemProperty -Path $RunKey -Name "TypewriterDaemon" -ErrorAction SilentlyContinue
}

$UninstallKey = "HKCU:\Software\Microsoft\Windows\CurrentVersion\Uninstall\TypewriterDaemon"
if (Test-Path $UninstallKey) {
    Remove-Item -Path $UninstallKey -Recurse -Force -ErrorAction SilentlyContinue
}

$UserPath = [Environment]::GetEnvironmentVariable("Path", "User")
if ($UserPath) {
    $Filtered = ($UserPath -split ";") | Where-Object {
        -not [string]::IsNullOrWhiteSpace($_) -and
        -not $_.Equals($InstallDir, [System.StringComparison]::OrdinalIgnoreCase)
    }
    [Environment]::SetEnvironmentVariable("Path", ($Filtered -join ";"), "User")
}

if (Test-Path $InstallDir) {
    Remove-Item -Path $InstallDir -Recurse -Force -ErrorAction SilentlyContinue
}

Write-Output "Uninstalled TypewriterDaemon from $InstallDir (config in %APPDATA%\typewriterd preserved)."
