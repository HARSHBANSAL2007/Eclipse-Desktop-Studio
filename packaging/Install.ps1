[CmdletBinding()]
param(
    [string]$InstallRoot = (Join-Path ([Environment]::GetFolderPath('LocalApplicationData')) 'Programs/Eclipse'),
    [string]$ProgramsFolder = [Environment]::GetFolderPath('Programs')
)

$ErrorActionPreference = 'Stop'
$manifest = Get-Content -Raw -LiteralPath (Join-Path $PSScriptRoot 'package.json') | ConvertFrom-Json
if ($manifest.version -notmatch '^\d+\.\d+\.\d+$') { throw 'Invalid Eclipse package version.' }
$target = Join-Path ([IO.Path]::GetFullPath($InstallRoot)) $manifest.version
$program = Join-Path $target 'Eclipse.exe'
$shell = New-Object -ComObject WScript.Shell
$shortcutPath = Join-Path $ProgramsFolder 'Eclipse.lnk'
$payload = @('Eclipse.exe', 'EclipseTaskbarTapV22.dll', 'README.md', 'LICENSE', 'THIRD_PARTY_NOTICES.md',
    'Uninstall.ps1', 'package.json', 'LICENSE-CPPWINRT.txt')

foreach ($name in $payload) {
    $source = Join-Path $PSScriptRoot $name
    if (!(Test-Path -LiteralPath $source -PathType Leaf)) { throw "Missing package file: $name" }
    if ($name -in 'Eclipse.exe','EclipseTaskbarTapV22.dll') {
        $expected = $manifest.hashes.PSObject.Properties[$name].Value
        if (!$expected -or (Get-FileHash -LiteralPath $source -Algorithm SHA256).Hash -ne $expected) {
            throw "SHA-256 verification failed for $name."
        }
    }
}
$null = New-Item -ItemType Directory -Path $InstallRoot,$ProgramsFolder -Force
if (Test-Path -LiteralPath $shortcutPath) {
    $oldTarget = $shell.CreateShortcut($shortcutPath).TargetPath
    $rootPrefix = [IO.Path]::GetFullPath($InstallRoot).TrimEnd('\','/') + [IO.Path]::DirectorySeparatorChar
    if (!$oldTarget.StartsWith($rootPrefix, [StringComparison]::OrdinalIgnoreCase)) {
        throw 'The existing Eclipse shortcut points outside this installation directory.'
    }
}
if (Test-Path -LiteralPath $target) {
    foreach ($name in $payload) {
        $installed = Join-Path $target $name
        if (!(Test-Path -LiteralPath $installed -PathType Leaf) -or
            (Get-FileHash -LiteralPath $installed).Hash -ne (Get-FileHash -LiteralPath (Join-Path $PSScriptRoot $name)).Hash) {
            throw "This version already exists with different files. Uninstall it before installing this package."
        }
    }
} else {
    $stage = Join-Path $InstallRoot ('.eclipse-' + [Guid]::NewGuid().ToString('N'))
    $null = New-Item -ItemType Directory -Path $stage
    try {
        foreach ($name in $payload) { Copy-Item -LiteralPath (Join-Path $PSScriptRoot $name) -Destination $stage }
        [IO.Directory]::Move($stage, $target)
    } finally {
        if (Test-Path -LiteralPath $stage -PathType Container) {
            foreach ($name in $payload) {
                $copy = Join-Path $stage $name
                if (Test-Path -LiteralPath $copy -PathType Leaf) { Remove-Item -LiteralPath $copy }
            }
            [IO.Directory]::Delete($stage)
        }
    }
}
$shortcut = $shell.CreateShortcut($shortcutPath)
$shortcut.TargetPath = $program
$shortcut.WorkingDirectory = $target
$shortcut.Description = 'Eclipse Desktop Studio'
$shortcut.Save()
Write-Output $program
