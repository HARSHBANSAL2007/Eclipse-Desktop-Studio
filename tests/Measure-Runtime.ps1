[CmdletBinding()]
param(
    [Parameter(Mandatory)][string]$Executable,
    [Parameter(Mandatory)][string]$OutputDirectory,
    [ValidateRange(8,60)][int]$Seconds = 15
)

$ErrorActionPreference = 'Stop'
$exe = (Resolve-Path -LiteralPath $Executable).Path
$profile = New-Item -ItemType Directory -Path (Join-Path $OutputDirectory ('profile-' + [Guid]::NewGuid().ToString('N'))) -Force
@('version=1','clock=0','islandEnabled=0','lyricsEnabled=0','atmosphereEnabled=0','shellEnabled=0',
  'flyoutQuickEnabled=0','flyoutNotificationEnabled=0','flyoutSearchEnabled=0') |
    Set-Content -LiteralPath (Join-Path $profile.FullName 'settings.ini') -Encoding ascii
Add-Type @'
using System;
using System.Runtime.InteropServices;
public static class ReleaseWindows {
    [DllImport("user32.dll",CharSet=CharSet.Unicode)] public static extern IntPtr FindWindow(string cls,string title);
    [DllImport("user32.dll")] public static extern uint GetWindowThreadProcessId(IntPtr h,out uint pid);
    [DllImport("user32.dll")] public static extern bool PostMessage(IntPtr h,uint msg,UIntPtr w,IntPtr l);
    [DllImport("user32.dll")] public static extern bool IsWindowVisible(IntPtr h);
}
'@
function Wait-For([scriptblock]$Condition,[string]$Name) {
    $elapsed=[Diagnostics.Stopwatch]::StartNew()
    do { if (&$Condition) {return}; Start-Sleep -Milliseconds 120 } while($elapsed.ElapsedMilliseconds -lt 6500)
    if ($app -and $app.HasExited) { throw "Eclipse exited early with code $($app.ExitCode)." }; throw "Timed out waiting for $Name."
}
if([ReleaseWindows]::FindWindow('Eclipse.DesktopSettings',[NullString]::Value).ToInt64()){throw 'Exit the current Eclipse instance first.'}
$app=Start-Process -FilePath $exe -ArgumentList ('--tray --profile-dir "'+$profile.FullName+'"') -PassThru
$window=[IntPtr]::Zero
try {
    Wait-For {
        $script:window=[ReleaseWindows]::FindWindow('Eclipse.DesktopSettings',[NullString]::Value)
        $owner=[uint32]0
        [void][ReleaseWindows]::GetWindowThreadProcessId($window,[ref]$owner)
        $owner -eq $app.Id
    } 'isolated Eclipse instance'
    if([ReleaseWindows]::IsWindowVisible($window)){throw 'The tray baseline started with a visible dashboard.'}
    Start-Sleep -Seconds 2
    $start=(Get-Process -Id $app.Id).TotalProcessorTime.TotalSeconds
    $clock=[Diagnostics.Stopwatch]::StartNew()
    $memory=while($clock.Elapsed.TotalSeconds -lt $Seconds){
        $p=Get-Process -Id $app.Id
        [pscustomobject]@{WorkingSetMiB=$p.WorkingSet64/1MB;PrivateMiB=$p.PrivateMemorySize64/1MB}
        Start-Sleep -Milliseconds 500
    }
    $elapsed=$clock.Elapsed.TotalSeconds
    $end=(Get-Process -Id $app.Id).TotalProcessorTime.TotalSeconds
    $logical=[Environment]::ProcessorCount
    [ordered]@{
        scenario='Tray idle, optional desktop modules off'
        seconds=[Math]::Round($elapsed,2)
        samples=@($memory).Count
        logicalProcessors=$logical
        meanWorkingSetMiB=[Math]::Round(($memory|Measure-Object WorkingSetMiB -Average).Average,2)
        meanPrivateMiB=[Math]::Round(($memory|Measure-Object PrivateMiB -Average).Average,2)
        normalizedCpuPercent=[Math]::Round(100*($end-$start)/$elapsed/$logical,3)
    } | ConvertTo-Json | Set-Content -LiteralPath (Join-Path $OutputDirectory 'performance.json')
} finally {
    if(!$app.HasExited -and $window.ToInt64()){
        [void][ReleaseWindows]::PostMessage($window,0x111,[UIntPtr]104,0)
        if(!$app.WaitForExit(9000)){throw 'Isolated Eclipse did not exit cleanly.'}
    }
}
