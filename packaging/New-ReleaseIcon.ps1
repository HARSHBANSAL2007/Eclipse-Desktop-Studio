$ErrorActionPreference = 'Stop'
Add-Type -AssemblyName System.Drawing
$icon = Join-Path (Split-Path $PSScriptRoot -Parent) 'src/eclipse.ico'
$frames = foreach ($size in 16, 32, 48, 64, 256) {
    $bitmap = [Drawing.Bitmap]::new($size, $size)
    $draw = [Drawing.Graphics]::FromImage($bitmap)
    $background = [Drawing.SolidBrush]::new([Drawing.Color]::FromArgb(20, 24, 37))
    $light = [Drawing.SolidBrush]::new([Drawing.Color]::FromArgb(255, 202, 153))
    $orbit = [Drawing.Pen]::new([Drawing.Color]::FromArgb(241, 156, 120), 11)
    $image = [IO.MemoryStream]::new()
    try {
        $draw.SmoothingMode = [Drawing.Drawing2D.SmoothingMode]::AntiAlias
        $draw.ScaleTransform($size / 256.0, $size / 256.0)
        $draw.FillEllipse($background, 8, 8, 240, 240)
        $orbit.StartCap = $orbit.EndCap = [Drawing.Drawing2D.LineCap]::Round
        $draw.DrawArc($orbit, 54, 54, 148, 148, 14, 301)
        $draw.FillEllipse($light, 178, 54, 28, 28)
        $bitmap.Save($image, [Drawing.Imaging.ImageFormat]::Png)
        @{ Size = $size; Bytes = $image.ToArray() }
    } finally {
        $draw.Dispose()
        $bitmap.Dispose()
        $background.Dispose()
        $light.Dispose()
        $orbit.Dispose()
        $image.Dispose()
    }
}
$writer = [IO.BinaryWriter]::new([IO.File]::Create($icon))
try {
    $writer.Write([uint16]0)
    $writer.Write([uint16]1)
    $writer.Write([uint16]$frames.Count)
    $offset = 6 + 16 * $frames.Count
    foreach ($frame in $frames) {
        $dimension = [byte]($frame.Size % 256)
        $writer.Write($dimension)
        $writer.Write($dimension)
        $writer.Write([uint16]0)
        $writer.Write([uint16]1)
        $writer.Write([uint16]32)
        $writer.Write([uint32]$frame.Bytes.Length)
        $writer.Write([uint32]$offset)
        $offset += $frame.Bytes.Length
    }
    foreach ($frame in $frames) { $writer.Write([byte[]]$frame.Bytes) }
} finally { $writer.Dispose() }
