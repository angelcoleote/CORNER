param(
    [string]$AssetsDir = "assets"
)

Add-Type -AssemblyName System.Drawing

function Make-TransparentBlack([System.Drawing.Bitmap]$bmp) {
    # Si la esquina (0,0) es opaca y casi negra, vuelve transparente el fondo negro
    $c0 = $bmp.GetPixel(0, 0)
    if ($c0.A -gt 240 -and $c0.R -lt 25 -and $c0.G -lt 25 -and $c0.B -lt 25) {
        $out = New-Object System.Drawing.Bitmap($bmp.Width, $bmp.Height, [System.Drawing.Imaging.PixelFormat]::Format32bppArgb)
        for ($y = 0; $y -lt $bmp.Height; $y++) {
            for ($x = 0; $x -lt $bmp.Width; $x++) {
                $p = $bmp.GetPixel($x, $y)
                $lum = [Math]::Max($p.R, [Math]::Max($p.G, $p.B))
                if ($lum -lt 24) {
                    $out.SetPixel($x, $y, [System.Drawing.Color]::FromArgb(0, 0, 0, 0))
                } elseif ($lum -lt 80) {
                    $alpha = [int]((($lum - 24) / 56.0) * 255)
                    $out.SetPixel($x, $y, [System.Drawing.Color]::FromArgb($alpha, $p.R, $p.G, $p.B))
                } else {
                    $out.SetPixel($x, $y, $p)
                }
            }
        }
        return $out
    }
    return $bmp
}

function Write-MultiResIco([string]$SrcPng, [string]$OutIco, [int[]]$Sizes, [switch]$StripBlack) {
    $orig = [System.Drawing.Bitmap]::FromFile((Resolve-Path $SrcPng))
    if ($StripBlack) {
        $srcBmp = Make-TransparentBlack $orig
        if (-not [object]::ReferenceEquals($srcBmp, $orig)) { $orig.Dispose() }
    } else {
        $srcBmp = $orig
    }

    $pngBlobs = @()
    foreach ($sz in $Sizes) {
        $resized = New-Object System.Drawing.Bitmap($sz, $sz, [System.Drawing.Imaging.PixelFormat]::Format32bppArgb)
        $g = [System.Drawing.Graphics]::FromImage($resized)
        $g.InterpolationMode = [System.Drawing.Drawing2D.InterpolationMode]::HighQualityBicubic
        $g.SmoothingMode = [System.Drawing.Drawing2D.SmoothingMode]::HighQuality
        $g.PixelOffsetMode = [System.Drawing.Drawing2D.PixelOffsetMode]::HighQuality
        $g.Clear([System.Drawing.Color]::Transparent)
        $g.DrawImage($srcBmp, 0, 0, $sz, $sz)
        $g.Dispose()

        $ms = New-Object System.IO.MemoryStream
        $resized.Save($ms, [System.Drawing.Imaging.ImageFormat]::Png)
        $pngBlobs += ,$ms.ToArray()
        $ms.Dispose()
        $resized.Dispose()
    }
    $srcBmp.Dispose()

    $fs = [System.IO.File]::Open((Join-Path (Get-Location) $OutIco), [System.IO.FileMode]::Create, [System.IO.FileAccess]::Write)
    $bw = New-Object System.IO.BinaryWriter($fs)
    # ICONDIR header: reserved=0, type=1 (icon), count
    $bw.Write([uint16]0)
    $bw.Write([uint16]1)
    $bw.Write([uint16]$Sizes.Count)

    $offset = 6 + (16 * $Sizes.Count)
    for ($i = 0; $i -lt $Sizes.Count; $i++) {
        $sz = $Sizes[$i]
        $blob = $pngBlobs[$i]
        $wByte = if ($sz -ge 256) { [byte]0 } else { [byte]$sz }
        $bw.Write($wByte)
        $bw.Write($wByte)
        $bw.Write([byte]0) # color count
        $bw.Write([byte]0) # reserved
        $bw.Write([uint16]1) # planes
        $bw.Write([uint16]32) # bpp
        $bw.Write([uint32]$blob.Length)
        $bw.Write([uint32]$offset)
        $offset += $blob.Length
    }
    foreach ($blob in $pngBlobs) {
        $bw.Write($blob)
    }
    $bw.Close()
    $fs.Close()
}

Write-MultiResIco "$AssetsDir\corner-icon.png" "$AssetsDir\corner.ico" @(16, 24, 32, 48, 64, 256)
Write-MultiResIco "$AssetsDir\tray-active.png" "$AssetsDir\tray-active.ico" @(16, 24, 32) -StripBlack
Write-MultiResIco "$AssetsDir\tray-paused.png" "$AssetsDir\tray-paused.ico" @(16, 24, 32) -StripBlack
Write-Host "Generated corner.ico, tray-active.ico, tray-paused.ico"
