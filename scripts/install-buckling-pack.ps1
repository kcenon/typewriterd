param(
    [string]$TargetDir = ""
)

$ErrorActionPreference = "Stop"

if ([string]::IsNullOrWhiteSpace($TargetDir)) {
    $TargetDir = Join-Path $env:APPDATA "typewriterd\packs\buckling"
}

$UpstreamUrl = "https://github.com/zevv/bucklespring/archive/refs/heads/master.zip"
$TmpRoot = Join-Path ([System.IO.Path]::GetTempPath()) ("twd_buckling_" + [System.Guid]::NewGuid().ToString("N"))
New-Item -ItemType Directory -Path $TmpRoot -Force | Out-Null

try {
    $ZipFile = Join-Path $TmpRoot "bucklespring.zip"
    Write-Output "Downloading IBM Model M buckling spring samples from zevv/bucklespring..."
    Invoke-WebRequest -Uri $UpstreamUrl -OutFile $ZipFile -UseBasicParsing
    Expand-Archive -Path $ZipFile -DestinationPath $TmpRoot -Force

    $SrcRoot = Get-ChildItem -Path $TmpRoot -Directory -Filter "bucklespring-*" | Select-Object -First 1
    if (-not $SrcRoot -or -not (Test-Path (Join-Path $SrcRoot.FullName "wav"))) {
        throw "Failed to extract wav/ directory from upstream bucklespring archive."
    }

    New-Item -ItemType Directory -Path $TargetDir -Force | Out-Null
    Copy-Item -Path (Join-Path $SrcRoot.FullName "LICENSE") -Destination (Join-Path $TargetDir "LICENSE") -Force

    $RequiredWavs = @(
        "01-1.wav",
        "0e-0.wav", "0e-1.wav",
        "0f-1.wav",
        "10-0.wav", "10-1.wav", "11-1.wav", "12-0.wav", "12-1.wav", "13-1.wav", "14-0.wav", "14-1.wav",
        "15-1.wav", "16-0.wav", "16-1.wav", "17-1.wav", "18-1.wav", "19-1.wav",
        "1c-0.wav", "1c-1.wav",
        "1d-1.wav",
        "1e-0.wav", "1e-1.wav", "1f-1.wav", "20-0.wav", "20-1.wav", "21-1.wav", "22-0.wav", "22-1.wav", "23-1.wav",
        "2a-0.wav", "2a-1.wav", "2c-0.wav", "2e-0.wav", "30-0.wav",
        "36-0.wav", "36-1.wav", "38-1.wav",
        "39-0.wav", "39-1.wav",
        "3a-1.wav", "3b-1.wav", "3c-1.wav", "3d-1.wav", "3e-1.wav", "3f-1.wav", "40-1.wav", "41-1.wav", "44-1.wav",
        "5b-1.wav", "60-1.wav", "61-1.wav", "64-1.wav",
        "66-1.wav", "67-1.wav", "68-1.wav", "69-1.wav", "6a-1.wav", "6b-1.wav", "6c-1.wav", "6d-1.wav", "6f-1.wav",
        "7d-1.wav", "ff-1.wav"
    )

    foreach ($f in $RequiredWavs) {
        $srcWav = Join-Path (Join-Path $SrcRoot.FullName "wav") $f
        if (-not (Test-Path $srcWav)) {
            throw "Missing expected upstream WAV: $f"
        }
        Copy-Item -Path $srcWav -Destination (Join-Path $TargetDir $f) -Force
    }

    $Manifest = @'
{
  "name": "buckling",
  "normal": [
    "10-1.wav", "11-1.wav", "12-1.wav", "13-1.wav",
    "14-1.wav", "15-1.wav", "16-1.wav", "17-1.wav",
    "18-1.wav", "19-1.wav", "1e-1.wav", "1f-1.wav",
    "20-1.wav", "21-1.wav", "22-1.wav", "23-1.wav"
  ],
  "space": ["39-1.wav"],
  "return": ["1c-1.wav", "60-1.wav"],
  "backspace": ["0e-1.wav"],
  "forward_delete": ["6f-1.wav"],
  "tab": ["0f-1.wav"],
  "escape": ["01-1.wav"],
  "arrow": ["67-1.wav", "69-1.wav", "6a-1.wav", "6c-1.wav"],
  "navigation": ["66-1.wav", "68-1.wav", "6b-1.wav", "6d-1.wav"],
  "function_key": ["3b-1.wav", "3e-1.wav", "41-1.wav", "44-1.wav"],
  "modifier_shift": ["2a-1.wav", "36-1.wav"],
  "modifier_control": ["1d-1.wav", "61-1.wav"],
  "modifier_option": ["38-1.wav", "64-1.wav"],
  "modifier_command": ["7d-1.wav", "5b-1.wav"],
  "caps_lock": ["3a-1.wav"],
  "fn_globe": ["ff-1.wav"],
  "media_volume": ["3b-1.wav", "3c-1.wav"],
  "media_brightness": ["3d-1.wav", "3e-1.wav"],
  "media_playback": ["3f-1.wav", "40-1.wav"],
  "system_aux": ["ff-1.wav"],
  "key_up": [
    "10-0.wav", "12-0.wav", "14-0.wav", "16-0.wav", "1e-0.wav",
    "20-0.wav", "22-0.wav", "2c-0.wav", "2e-0.wav", "30-0.wav"
  ],
  "modifier_up": ["2a-0.wav", "36-0.wav", "39-0.wav", "1c-0.wav", "0e-0.wav"]
}
'@
    [System.IO.File]::WriteAllText((Join-Path $TargetDir "pack.json"), $Manifest, [System.Text.UTF8Encoding]::new($false))
    Write-Output "Installed IBM Model M buckling spring pack ($($RequiredWavs.Count) WAVs) -> $TargetDir"
    Write-Output "Upstream WAV samples are licensed under GPL-2.0 (see $(Join-Path $TargetDir 'LICENSE'))."
} finally {
    if (Test-Path $TmpRoot) {
        Remove-Item -Path $TmpRoot -Recurse -Force -ErrorAction SilentlyContinue
    }
}
