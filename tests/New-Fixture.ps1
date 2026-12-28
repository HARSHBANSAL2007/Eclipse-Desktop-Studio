$ErrorActionPreference = 'Stop'
Add-Type -AssemblyName System.Drawing
$bitmap = [Drawing.Bitmap]::new(8,8)
try {
    $bitmap.SetPixel(3,3,[Drawing.Color]::Coral)
    $bitmap.Save((Join-Path $PSScriptRoot '../build/test-results/fixture.png'), [Drawing.Imaging.ImageFormat]::Png)
} finally { $bitmap.Dispose() }
