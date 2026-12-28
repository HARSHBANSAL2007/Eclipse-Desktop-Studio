param(
    [string]$Publisher = 'CN=Eclipse Desktop',
    [string]$MakeAppx,
    [string]$StageDirectory,
    [string]$BinaryDirectory,
    [switch]$UnsignedTest
)

$ErrorActionPreference = 'Stop'
$root = Split-Path $PSScriptRoot
if (!$MakeAppx) {
    $tool = Get-Command MakeAppx.exe -ErrorAction SilentlyContinue
    if ($tool) { $MakeAppx = $tool.Source }
    else {
        $cached = Get-ChildItem -LiteralPath (Join-Path $root 'build\toolchain') -Filter MakeAppx.exe -Recurse -ErrorAction SilentlyContinue |
            Where-Object { $_.Directory.Name -eq 'x64' } | Select-Object -First 1
        if ($cached) { $MakeAppx = $cached.FullName }
    }
}
if (!$MakeAppx) { throw 'MakeAppx.exe is required. Install the Windows SDK or pass -MakeAppx.' }

$stage = if ($StageDirectory) { $StageDirectory } else { Join-Path $root 'build\msix-stage' }
$binaries = if ($BinaryDirectory) { $BinaryDirectory } else { $root }
$assets = Join-Path $stage 'Assets'
[void](New-Item -ItemType Directory -Path $assets -Force)
Copy-Item -LiteralPath (Join-Path $binaries 'Eclipse.exe'),(Join-Path $binaries 'EclipseTaskbarTapV22.dll') -Destination $stage
[xml]$manifest = Get-Content -Raw -LiteralPath (Join-Path $PSScriptRoot 'AppxManifest.xml')
if ($UnsignedTest) {
    $Publisher += ', OID.2.25.311729368913984317654407730594956997722=1'
}
$manifest.Package.Identity.Publisher = $Publisher
$manifest.Save((Join-Path $stage 'AppxManifest.xml'))

Add-Type -AssemblyName System.Drawing
$icon = [Drawing.Icon]::new((Join-Path $root 'src\eclipse.ico'), 256, 256)
$image = $icon.ToBitmap()
try {
    foreach ($size in 44, 50, 150) {
        $bitmap = [Drawing.Bitmap]::new($size, $size)
        $draw = [Drawing.Graphics]::FromImage($bitmap)
        try {
            $draw.InterpolationMode = [Drawing.Drawing2D.InterpolationMode]::HighQualityBicubic
            $draw.DrawImage($image, 0, 0, $size, $size)
            $name = if ($size -eq 50) { 'Store.png' } else { "Square$size.png" }
            $bitmap.Save((Join-Path $assets $name), [Drawing.Imaging.ImageFormat]::Png)
        } finally { $draw.Dispose(); $bitmap.Dispose() }
    }
} finally { $image.Dispose(); $icon.Dispose() }

$file = if ($UnsignedTest) { 'Eclipse-unsigned-test.msix' } else { 'Eclipse.msix' }
$output = Join-Path $root "build\$file"
& $MakeAppx pack /d $stage /p $output /o
if ($LASTEXITCODE) { throw "MakeAppx failed with exit code $LASTEXITCODE." }
Write-Output $output
