param(
    [string]$SourcePng = "",
    [string]$OutputIco = ""
)

$ErrorActionPreference = "Stop"

$ScriptDir = Split-Path -Parent $MyInvocation.MyCommand.Path
$RepoRoot = Split-Path -Parent $ScriptDir

if ([string]::IsNullOrWhiteSpace($SourcePng)) {
    $SourcePng = Join-Path $RepoRoot "packaging\macos\AppIcon.png"
}
if ([string]::IsNullOrWhiteSpace($OutputIco)) {
    $OutputIco = Join-Path $RepoRoot "packaging\windows\AppIcon.ico"
}

if (-not (Test-Path $SourcePng)) {
    throw "Source PNG not found: $SourcePng"
}

Add-Type -AssemblyName System.Drawing

$sizes = @(16, 24, 32, 48, 64, 256)
$srcImage = [System.Drawing.Image]::FromFile($SourcePng)
$pngBuffers = @()

try {
    foreach ($sz in $sizes) {
        $bmp = New-Object System.Drawing.Bitmap($sz, $sz, [System.Drawing.Imaging.PixelFormat]::Format32bppArgb)
        $gfx = [System.Drawing.Graphics]::FromImage($bmp)
        try {
            $gfx.InterpolationMode = [System.Drawing.Drawing2D.InterpolationMode]::HighQualityBicubic
            $gfx.SmoothingMode = [System.Drawing.Drawing2D.SmoothingMode]::HighQuality
            $gfx.PixelOffsetMode = [System.Drawing.Drawing2D.PixelOffsetMode]::HighQuality
            $gfx.CompositingQuality = [System.Drawing.Drawing2D.CompositingQuality]::HighQuality
            $gfx.Clear([System.Drawing.Color]::Transparent)
            $gfx.DrawImage($srcImage, 0, 0, $sz, $sz)
        } finally {
            $gfx.Dispose()
        }
        $ms = New-Object System.IO.MemoryStream
        $bmp.Save($ms, [System.Drawing.Imaging.ImageFormat]::Png)
        $bmp.Dispose()
        $pngBuffers += ,($ms.ToArray())
        $ms.Dispose()
    }
} finally {
    $srcImage.Dispose()
}

$outDir = Split-Path -Parent $OutputIco
if (-not (Test-Path $outDir)) {
    New-Item -ItemType Directory -Path $outDir -Force | Out-Null
}

$fs = [System.IO.File]::Open($OutputIco, [System.IO.FileMode]::Create, [System.IO.FileAccess]::Write)
$bw = New-Object System.IO.BinaryWriter($fs)
try {
    # ICONDIR header: reserved(2)=0, type(2)=1 (ICO), count(2)
    $bw.Write([UInt16]0)
    $bw.Write([UInt16]1)
    $bw.Write([UInt16]$sizes.Count)

    $offset = 6 + (16 * $sizes.Count)
    for ($i = 0; $i -lt $sizes.Count; $i++) {
        $sz = $sizes[$i]
        $dimByte = if ($sz -ge 256) { [byte]0 } else { [byte]$sz }
        $bytes = $pngBuffers[$i]
        $bw.Write($dimByte)              # width
        $bw.Write($dimByte)              # height
        $bw.Write([byte]0)               # color count
        $bw.Write([byte]0)               # reserved
        $bw.Write([UInt16]1)             # planes
        $bw.Write([UInt16]32)            # bpp
        $bw.Write([UInt32]$bytes.Length) # size
        $bw.Write([UInt32]$offset)       # offset
        $offset += $bytes.Length
    }

    foreach ($bytes in $pngBuffers) {
        $bw.Write($bytes)
    }
} finally {
    $bw.Dispose()
    $fs.Dispose()
}

Write-Output "Generated $OutputIco ($($sizes -join ', ') px)"
