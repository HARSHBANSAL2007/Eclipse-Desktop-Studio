$ErrorActionPreference = 'Stop'
$bin = Join-Path (Split-Path $PSScriptRoot -Parent) 'build/test-results'
$fixture = Join-Path $bin 'fixture.png'
if (!(Test-Path -LiteralPath $fixture -PathType Leaf)) { & (Join-Path $PSScriptRoot 'New-Fixture.ps1') }
$session = Join-Path $bin ([Guid]::NewGuid().ToString('N'))
foreach ($test in @('lyrics-parser','library','desktop-skins')) {
    $program = Join-Path $bin "verify-$test.exe"
    $testArgs = @((Join-Path $session $test))
    if ($test -eq 'desktop-skins') { $testArgs += $fixture }
    & $program @testArgs
    if ($LASTEXITCODE -ne 0) { throw "Regression check $test returned $LASTEXITCODE." }
}
