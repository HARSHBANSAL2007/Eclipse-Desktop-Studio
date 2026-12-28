[CmdletBinding()]
param([string]$OutputDirectory)

$ErrorActionPreference = 'Stop'
$root = Split-Path $PSScriptRoot -Parent
if (!$OutputDirectory) { $OutputDirectory = Join-Path $root 'dist' }
[xml]$appx = Get-Content -Raw -LiteralPath (Join-Path $PSScriptRoot 'AppxManifest.xml')
$version = (([version]$appx.Package.Identity.Version).ToString(3))
$binaryNames = @('Eclipse.exe','EclipseTaskbarTapV22.dll')
$payload = @{}
foreach ($name in $binaryNames + @('README.md','LICENSE','THIRD_PARTY_NOTICES.md','LICENSE-CPPWINRT.txt')) {
    $payload[$name] = Join-Path $root $name
}
foreach ($name in 'Install.ps1','Uninstall.ps1') { $payload[$name] = Join-Path $PSScriptRoot $name }
$checks = [ordered]@{}
foreach ($name in $binaryNames) { $checks[$name] = (Get-FileHash -LiteralPath $payload[$name] -Algorithm SHA256).Hash }
$stage = Join-Path (Join-Path $root 'build') ('portable-' + [Guid]::NewGuid().ToString('N'))
$null = New-Item -ItemType Directory -Path $stage,$OutputDirectory -Force
try {
    foreach ($source in $payload.Values) { Copy-Item -LiteralPath $source -Destination $stage }
    [ordered]@{version=$version; hashes=$checks} | ConvertTo-Json | Set-Content -LiteralPath (Join-Path $stage 'package.json') -Encoding utf8
    $zip = Join-Path $OutputDirectory "Eclipse-$version-windows-x64.zip"
    Compress-Archive -Path (Join-Path $stage '*') -DestinationPath $zip -CompressionLevel Optimal -Force
    $installer = Join-Path $OutputDirectory "Eclipse-$version-windows-x64-installer.zip"
    Move-Item -LiteralPath $zip -Destination $installer -Force
    foreach ($name in 'Install.ps1','Uninstall.ps1','package.json') {
        Remove-Item -LiteralPath (Join-Path $stage $name)
    }
    Compress-Archive -Path (Join-Path $stage '*') -DestinationPath $zip -CompressionLevel Optimal -Force
    $sums = foreach ($archive in $installer,$zip) {
        $sum = (Get-FileHash -LiteralPath $archive -Algorithm SHA256).Hash.ToLowerInvariant()
        "$sum  $(Split-Path $archive -Leaf)"
    }
    $sums | Set-Content -LiteralPath (Join-Path $OutputDirectory 'SHA256SUMS.txt') -Encoding ascii
    Write-Output $installer,$zip
} finally {
    foreach ($name in @($payload.Keys) + 'package.json') {
        $item = Join-Path $stage $name
        if (Test-Path -LiteralPath $item -PathType Leaf) { Remove-Item -LiteralPath $item }
    }
    [IO.Directory]::Delete($stage)
}
