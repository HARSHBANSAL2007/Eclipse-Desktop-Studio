[CmdletBinding()]
param([string]$Root = (Join-Path ([IO.Path]::GetTempPath()) ('Eclipse-Installer-QA-' + [Guid]::NewGuid().ToString('N'))))

$ErrorActionPreference = 'Stop'
$repo = Split-Path $PSScriptRoot -Parent
$archive = Get-ChildItem -LiteralPath (Join-Path $repo 'dist') -Filter 'Eclipse-*-windows-x64-installer.zip' -File | Select-Object -First 1
if (!$archive) { throw 'Build the ZIP first.' }
$package = Join-Path $Root 'package'
$installedRoot = Join-Path $Root 'installed'
$programs = Join-Path $Root 'programs'
Expand-Archive -LiteralPath $archive.FullName -DestinationPath $package
$installer = Join-Path $package 'Install.ps1'
$exe = & $installer -InstallRoot $installedRoot -ProgramsFolder $programs
$exeAgain = & $installer -InstallRoot $installedRoot -ProgramsFolder $programs
if ($exeAgain -ne $exe) { throw 'Install is not repeatable.' }
$shortcut = (New-Object -ComObject WScript.Shell).CreateShortcut((Join-Path $programs 'Eclipse.lnk'))
if ($shortcut.TargetPath -ne $exe) { throw 'Start menu shortcut points to the wrong file.' }
$uninstaller = Join-Path (Split-Path $exe -Parent) 'Uninstall.ps1'
& $uninstaller -ProgramsFolder $programs
if ((Test-Path -LiteralPath $exe) -or (Test-Path -LiteralPath (Join-Path $programs 'Eclipse.lnk'))) {
    throw 'Uninstall left the executable or shortcut.'
}
$sourceBinary = Join-Path $package 'Eclipse.exe'
[IO.File]::AppendAllText($sourceBinary,'Synthetic integrity test')
try {
    $null = & $installer -InstallRoot $installedRoot -ProgramsFolder $programs
    throw 'Installer accepted a modified executable.'
} catch {
    if ($_.Exception.Message -notmatch 'verification failed') { throw }
}
'PASS per-user install, repeat install, shortcut, uninstall and checksum rejection'
