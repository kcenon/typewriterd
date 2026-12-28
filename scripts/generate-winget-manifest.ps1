param(
    [string]$Version = "",
    [string]$InstallerSha256 = "",
    [string]$OutputPath = ""
)

$ErrorActionPreference = "Stop"

$ScriptDir = Split-Path -Parent $MyInvocation.MyCommand.Path
$RepoRoot = Split-Path -Parent $ScriptDir

if ([string]::IsNullOrWhiteSpace($Version)) {
    $CmakeText = Get-Content -Path (Join-Path $RepoRoot "CMakeLists.txt") -Raw
    if ($CmakeText -match 'project\(typewriterd\s+VERSION\s+([0-9]+\.[0-9]+\.[0-9]+)') {
        $Version = $Matches[1]
    } else {
        throw "Could not extract VERSION from CMakeLists.txt"
    }
}

if ([string]::IsNullOrWhiteSpace($OutputPath)) {
    $OutputPath = Join-Path $RepoRoot "packaging\winget\kcenon.TypewriterDaemon.yaml"
}

if ([string]::IsNullOrWhiteSpace($InstallerSha256)) {
    $InstallerSha256 = "0000000000000000000000000000000000000000000000000000000000000000"
}
$InstallerSha256 = $InstallerSha256.ToUpperInvariant()

$Yaml = @"
PackageIdentifier: kcenon.TypewriterDaemon
PackageVersion: $Version
PackageLocale: en-US
Publisher: kcenon
PublisherUrl: https://github.com/kcenon
PublisherSupportUrl: https://github.com/kcenon/typewriterd/issues
PackageName: TypewriterDaemon
PackageUrl: https://github.com/kcenon/typewriterd
License: MIT
LicenseUrl: https://github.com/kcenon/typewriterd/blob/main/LICENSE
ShortDescription: Low-latency buckling-spring and typewriter keystroke audio daemon
Tags:
  - audio
  - keyboard
  - mechanical-keyboard
  - typewriter
  - buckling-spring
  - wasapi
InstallerType: exe
Scope: user
InstallerSwitches:
  Silent: --silent
  SilentWithProgress: --silent
Installers:
  - Architecture: x64
    InstallerUrl: https://github.com/kcenon/typewriterd/releases/download/v$Version/TypewriterDaemon-$Version-windows-x64-setup.exe
    InstallerSha256: $InstallerSha256
ManifestType: singleton
ManifestVersion: 1.6.0
"@

$OutDir = Split-Path -Parent $OutputPath
if (-not (Test-Path $OutDir)) {
    New-Item -ItemType Directory -Path $OutDir -Force | Out-Null
}
[System.IO.File]::WriteAllText($OutputPath, $Yaml.TrimEnd("`r", "`n") + "`n", [System.Text.UTF8Encoding]::new($false))
Write-Output "Generated WinGet manifest -> $OutputPath"
