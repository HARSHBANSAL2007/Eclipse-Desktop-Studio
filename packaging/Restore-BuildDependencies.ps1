[CmdletBinding()]
param([string]$LocalPackage)

$ErrorActionPreference = 'Stop'
$version = '3.1.261203.4'
$sha256 = 'B4ED7506FF6FEB92019A8A372E37F42B7313B2F7944AA298F18E788D67AC7DB2'
$directory = Join-Path (Split-Path $PSScriptRoot -Parent) 'build/projection'
$archive = Join-Path $directory 'cppwinrt.zip'
New-Item -ItemType Directory -Force -Path $directory | Out-Null
if ($LocalPackage) {
    Copy-Item -LiteralPath $LocalPackage -Destination $archive
} else {
    $url = "https://api.nuget.org/v3-flatcontainer/microsoft.windows.cppwinrt/$version/microsoft.windows.cppwinrt.$version.nupkg"
    Invoke-WebRequest -UseBasicParsing -Uri $url -OutFile $archive
}
if ((Get-FileHash -LiteralPath $archive -Algorithm SHA256).Hash -ne $sha256) {
    throw 'The C++/WinRT archive did not match its pinned SHA-256.'
}
Expand-Archive -LiteralPath $archive -DestinationPath $directory -Force
