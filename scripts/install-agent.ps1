param(
    [string]$InstallDir = "",
    [switch]$DspOnly,
    [switch]$NoStart,
    [switch]$NoAutoStart
)

$ErrorActionPreference = "Stop"

$ScriptDir = Split-Path -Parent $MyInvocation.MyCommand.Path
$RepoRoot = Split-Path -Parent $ScriptDir

if ([string]::IsNullOrWhiteSpace($InstallDir)) {
    $InstallDir = Join-Path $env:LOCALAPPDATA "Programs\TypewriterDaemon"
}

Write-Output "Building typewriterd (windows-release)..."
Push-Location $RepoRoot
try {
    cmake --preset windows-release
    if ($LASTEXITCODE -ne 0) { throw "cmake configure failed" }
    cmake --build --preset windows-release --target typewriterd typewriterctl
    if ($LASTEXITCODE -ne 0) { throw "cmake build failed" }
} finally {
    Pop-Location
}

$BuildOut = Join-Path $RepoRoot "build\windows-release\Release"
$DaemonSrc = Join-Path $BuildOut "typewriterd.exe"
$CtlSrc = Join-Path $BuildOut "typewriterctl.exe"

$InstalledCtl = Join-Path $InstallDir "typewriterctl.exe"
if (Test-Path $InstalledCtl) {
    & $InstalledCtl shutdown 2>$null | Out-Null
    Start-Sleep -Milliseconds 300
}

New-Item -ItemType Directory -Path $InstallDir -Force | Out-Null
Copy-Item -Path $DaemonSrc -Destination (Join-Path $InstallDir "typewriterd.exe") -Force
Copy-Item -Path $CtlSrc -Destination (Join-Path $InstallDir "typewriterctl.exe") -Force
Copy-Item -Path (Join-Path $RepoRoot "LICENSE") -Destination (Join-Path $InstallDir "LICENSE") -Force

if (-not $DspOnly) {
    $BucklingPack = Join-Path $env:APPDATA "typewriterd\packs\buckling\pack.json"
    if (-not (Test-Path $BucklingPack)) {
        & (Join-Path $ScriptDir "install-buckling-pack.ps1")
    }
}

# Add InstallDir to User PATH if absent
$UserPath = [Environment]::GetEnvironmentVariable("Path", "User")
$Parts = @()
if ($UserPath) {
    $Parts = $UserPath -split ";" | Where-Object { -not [string]::IsNullOrWhiteSpace($_) }
}
if (-not ($Parts | Where-Object { $_.Equals($InstallDir, [System.StringComparison]::OrdinalIgnoreCase) })) {
    $NewPath = ($Parts + $InstallDir) -join ";"
    [Environment]::SetEnvironmentVariable("Path", $NewPath, "User")
    Write-Output "Added $InstallDir to User PATH."
}

if (-not $NoAutoStart) {
    $RunKey = "HKCU:\Software\Microsoft\Windows\CurrentVersion\Run"
    $DaemonDst = Join-Path $InstallDir "typewriterd.exe"
    Set-ItemProperty -Path $RunKey -Name "TypewriterDaemon" -Value "`"$DaemonDst`""
}

if (-not $NoStart) {
    Start-Process -FilePath (Join-Path $InstallDir "typewriterd.exe") -WorkingDirectory $InstallDir
}

Write-Output "Installed TypewriterDaemon -> $InstallDir"
