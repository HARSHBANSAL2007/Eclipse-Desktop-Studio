$ErrorActionPreference = 'Stop'
$root = Split-Path $PSScriptRoot -Parent
$markers = '(?i)[A-Z]:[\\/]Users[\\/]|[A-Z]:[\\/]OneDrive[\\/]|BEGIN (?:RSA |EC |OPENSSH )?PRIVATE KEY|github_pat_[A-Za-z0-9_]{25,}|gh[pousr]_[A-Za-z0-9]{20,}'
foreach ($name in 'Eclipse.exe', 'EclipseTaskbarTapV22.dll') {
    $bytes = [IO.File]::ReadAllBytes((Join-Path $root $name))
    $strings = @(
        [Text.Encoding]::ASCII.GetString($bytes)
        [Text.Encoding]::Unicode.GetString($bytes)
        [Text.Encoding]::Unicode.GetString($bytes, 1, $bytes.Length - 1)
    )
    if ($strings | Where-Object { $_ -match $markers }) {
        throw "A credential or personal build path was found in $name."
    }
}
'PASS the release binaries contain no matching user paths or credential markers'
