[CmdletBinding(SupportsShouldProcess)]
param([string]$ProgramsFolder = [Environment]::GetFolderPath('Programs'))

$ErrorActionPreference = 'Stop'
$manifest = Get-Content -Raw -LiteralPath (Join-Path $PSScriptRoot 'package.json') | ConvertFrom-Json
if ($manifest.version -notmatch '^\d+\.\d+\.\d+$' -or (Split-Path $PSScriptRoot -Leaf) -ne $manifest.version) {
    throw 'Run this script from the installed Eclipse version directory.'
}
$program = Join-Path $PSScriptRoot 'Eclipse.exe'
if ((Get-FileHash -LiteralPath $program -Algorithm SHA256).Hash -ne $manifest.hashes.'Eclipse.exe') {
    throw 'The installed executable did not match this package.'
}
if (Get-Process -Name Eclipse -ErrorAction SilentlyContinue | Where-Object { $_.Path -eq $program }) {
    throw 'Exit Eclipse from its tray menu before uninstalling.'
}
if (!$PSCmdlet.ShouldProcess($PSScriptRoot, 'Uninstall this version of Eclipse')) { return }
$shortcutPath = Join-Path $ProgramsFolder 'Eclipse.lnk'
if (Test-Path -LiteralPath $shortcutPath -PathType Leaf) {
    $shell = New-Object -ComObject WScript.Shell
    if ($shell.CreateShortcut($shortcutPath).TargetPath -eq $program) { Remove-Item -LiteralPath $shortcutPath }
}
foreach ($name in 'Eclipse.exe','EclipseTaskbarTapV22.dll','README.md','LICENSE','THIRD_PARTY_NOTICES.md',
    'LICENSE-CPPWINRT.txt','package.json','Uninstall.ps1') {
    $file = Join-Path $PSScriptRoot $name
    if (Test-Path -LiteralPath $file -PathType Leaf) { Remove-Item -LiteralPath $file }
}
if (!(Get-ChildItem -LiteralPath $PSScriptRoot -Force | Select-Object -First 1)) {
    [IO.Directory]::Delete($PSScriptRoot)
}
