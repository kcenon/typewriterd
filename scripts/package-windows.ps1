param(
    [switch]$DspOnly,
    [string]$Output = "",
    [switch]$SkipBuild,
    [switch]$SkipTests
)

$ErrorActionPreference = "Stop"

$ScriptDir = Split-Path -Parent $MyInvocation.MyCommand.Path
$RepoRoot = Split-Path -Parent $ScriptDir

if ([string]::IsNullOrWhiteSpace($Output)) {
    $Output = Join-Path $RepoRoot "dist"
}

$CmakeText = Get-Content -Path (Join-Path $RepoRoot "CMakeLists.txt") -Raw
if ($CmakeText -match 'project\(typewriterd\s+VERSION\s+([0-9]+\.[0-9]+\.[0-9]+)') {
    $Version = $Matches[1]
} else {
    throw "Could not parse version from CMakeLists.txt"
}

Push-Location $RepoRoot
try {
    if (-not $SkipBuild) {
        Write-Output "Configuring and building Windows x64 Release..."
        cmake --preset windows-release
        if ($LASTEXITCODE -ne 0) { throw "cmake configure failed" }
        cmake --build --preset windows-release
        if ($LASTEXITCODE -ne 0) { throw "cmake build failed" }
    }
    if (-not $SkipTests) {
        Write-Output "Running unit tests..."
        ctest --preset windows-release --output-on-failure
        if ($LASTEXITCODE -ne 0) { throw "ctest failed" }
    }
} finally {
    Pop-Location
}

$ReleaseBin = Join-Path $RepoRoot "build\windows-release\Release"
$DaemonExe = Join-Path $ReleaseBin "typewriterd.exe"
$CtlExe = Join-Path $ReleaseBin "typewriterctl.exe"
$SetupStubExe = Join-Path $ReleaseBin "typewriterd_setup.exe"

foreach ($f in @($DaemonExe, $CtlExe, $SetupStubExe)) {
    if (-not (Test-Path $f)) {
        throw "Expected build artifact missing: $f"
    }
}

$StageRoot = Join-Path $RepoRoot "build\windows-stage"
if (Test-Path $StageRoot) {
    Remove-Item -Path $StageRoot -Recurse -Force
}
$PayloadDir = Join-Path $StageRoot "payload"
New-Item -ItemType Directory -Path $PayloadDir -Force | Out-Null

Copy-Item -Path $DaemonExe -Destination (Join-Path $PayloadDir "typewriterd.exe") -Force
Copy-Item -Path $CtlExe -Destination (Join-Path $PayloadDir "typewriterctl.exe") -Force
Copy-Item -Path (Join-Path $RepoRoot "LICENSE") -Destination (Join-Path $PayloadDir "LICENSE") -Force
Copy-Item -Path (Join-Path $RepoRoot "README.md") -Destination (Join-Path $PayloadDir "README.md") -Force

if (-not $DspOnly) {
    $UserBuckling = Join-Path $env:APPDATA "typewriterd\packs\buckling"
    $StagedBuckling = Join-Path $PayloadDir "packs\buckling"
    if (Test-Path (Join-Path $UserBuckling "pack.json")) {
        New-Item -ItemType Directory -Path $StagedBuckling -Force | Out-Null
        Copy-Item -Path (Join-Path $UserBuckling "*") -Destination $StagedBuckling -Recurse -Force
        Write-Output "Bundled local IBM Model M pack from $UserBuckling"
    } else {
        try {
            & (Join-Path $ScriptDir "install-buckling-pack.ps1") -TargetDir $StagedBuckling
        } catch {
            Write-Warning "Could not download upstream Model M WAV pack ($($_.Exception.Message)); continuing with built-in DSP packs."
        }
    }
}

# Optional Authenticode signing of binaries before packaging
if (-not [string]::IsNullOrWhiteSpace($env:SIGN_PFX) -and (Test-Path $env:SIGN_PFX)) {
    $SignTool = Get-Command signtool.exe -ErrorAction SilentlyContinue
    if ($SignTool) {
        $TsUrl = if ($env:SIGN_TIMESTAMP_URL) { $env:SIGN_TIMESTAMP_URL } else { "http://timestamp.digicert.com" }
        foreach ($bin in @((Join-Path $PayloadDir "typewriterd.exe"), (Join-Path $PayloadDir "typewriterctl.exe"))) {
            $argsList = @("sign", "/fd", "SHA256", "/f", $env:SIGN_PFX, "/tr", $TsUrl, "/td", "SHA256")
            if ($env:SIGN_PFX_PASSWORD) { $argsList += @("/p", $env:SIGN_PFX_PASSWORD) }
            $argsList += $bin
            & $SignTool.Source @argsList
            if ($LASTEXITCODE -ne 0) { throw "signtool failed for $bin" }
        }
    }
}

New-Item -ItemType Directory -Path $Output -Force | Out-Null

$ZipName = "TypewriterDaemon-$Version-windows-x64.zip"
$SetupName = "TypewriterDaemon-$Version-windows-x64-setup.exe"
$ZipPath = Join-Path $Output $ZipName
$SetupPath = Join-Path $Output $SetupName

if (Test-Path $ZipPath) { Remove-Item -Path $ZipPath -Force }
if (Test-Path $SetupPath) { Remove-Item -Path $SetupPath -Force }

# 1. Build portable ZIP archive
Compress-Archive -Path (Join-Path $PayloadDir "*") -DestinationPath $ZipPath -CompressionLevel Optimal

# 2. Build self-contained Setup EXE: [setup_stub.exe] + [payload.zip] + [56-byte TWDPKG01 footer]
$StubBytes = [System.IO.File]::ReadAllBytes($SetupStubExe)
$PayloadBytes = [System.IO.File]::ReadAllBytes($ZipPath)
$Sha256 = [System.Security.Cryptography.SHA256]::Create()
try {
    $PayloadHash = $Sha256.ComputeHash($PayloadBytes)
} finally {
    $Sha256.Dispose()
}

$OutFs = [System.IO.File]::Open($SetupPath, [System.IO.FileMode]::Create, [System.IO.FileAccess]::Write)
$Bw = New-Object System.IO.BinaryWriter($OutFs)
try {
    $Bw.Write($StubBytes)
    $Bw.Write($PayloadBytes)
    $Bw.Write([System.Text.Encoding]::ASCII.GetBytes("TWDPKG01"))
    $Bw.Write([UInt64]$StubBytes.LongLength)
    $Bw.Write([UInt64]$PayloadBytes.LongLength)
    $Bw.Write($PayloadHash)
} finally {
    $Bw.Dispose()
    $OutFs.Dispose()
}

# 3. Generate SHA256SUMS.txt and WinGet manifest
$ZipHashHex = (Get-FileHash -Path $ZipPath -Algorithm SHA256).Hash.ToLowerInvariant()
$SetupHashHex = (Get-FileHash -Path $SetupPath -Algorithm SHA256).Hash.ToLowerInvariant()

$SumsLines = @(
    "$SetupHashHex  $SetupName",
    "$ZipHashHex  $ZipName"
) -join "`n"
$SumsPath = Join-Path $Output "SHA256SUMS-windows.txt"
[System.IO.File]::WriteAllText($SumsPath, $SumsLines + "`n", [System.Text.UTF8Encoding]::new($false))

$WingetOut = Join-Path $Output "kcenon.TypewriterDaemon.yaml"
& (Join-Path $ScriptDir "generate-winget-manifest.ps1") -Version $Version -InstallerSha256 $SetupHashHex -OutputPath $WingetOut
& (Join-Path $ScriptDir "generate-winget-manifest.ps1") -Version $Version -InstallerSha256 $SetupHashHex -OutputPath (Join-Path $RepoRoot "packaging\winget\kcenon.TypewriterDaemon.yaml")

Write-Output ""
Write-Output "Windows release packages created in ${Output}:"
Get-ChildItem -Path $Output -Filter "*windows*" | Format-Table Name, Length -AutoSize
Write-Output "WinGet manifest: $WingetOut"
Write-Output "Checksums:       $SumsPath"
