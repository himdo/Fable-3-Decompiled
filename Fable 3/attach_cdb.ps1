# attach_cdb.ps1 [-WaitSeconds <n>] [-Cmds <file>] [-Log <file>]
#
# Waits for Fable3.exe to appear (the build takes minutes and the game only
# lives ~60-90 s once launched), then attaches the x86 command-line debugger to
# it and drives it with the given command script on stdin.
#
# cdb's own -pn does NOT wait for the process: it fails immediately with
# "Unable to find process 'Fable3.exe'" when nothing is running yet, so the
# wait has to happen here.
param(
    [int]$WaitSeconds = 400,
    [string]$Cmds = "cdb_cmds.txt",
    [string]$Log = "cdb_session.log"
)
$ErrorActionPreference = 'Continue'
$Cdb = 'C:\Program Files (x86)\Windows Kits\10\Debuggers\x86\cdb.exe'
$Here = Split-Path -Parent $MyInvocation.MyCommand.Path
$Cmds = Join-Path $Here $Cmds
$Log = Join-Path $Here $Log
$SymDir = Join-Path $Here 'Debug\Win32'

$t0 = Get-Date
$p = $null
while (((Get-Date) - $t0).TotalSeconds -lt $WaitSeconds) {
    $p = Get-Process -Name Fable3 -ErrorAction SilentlyContinue
    if ($p) { break }
    Start-Sleep -Milliseconds 250
}
if (-not $p) {
    Write-Output ('{0:HH:mm:ss} TIMEOUT: Fable3.exe never appeared within {1}s' -f (Get-Date), $WaitSeconds)
    exit 2
}
$attached = Get-Date
Write-Output ('{0:HH:mm:ss.fff} attaching cdb to pid={1}' -f $attached, $p.Id)

if (Test-Path $Log) { Remove-Item $Log -Force }
Get-Content $Cmds | & $Cdb -p $p.Id -y $SymDir -logo $Log 2>&1 | Out-Null
$done = Get-Date
$alive = -not (Get-Process -Id $p.Id -ErrorAction SilentlyContinue |
               Where-Object { -not $_.HasExited })
Write-Output ('{0:HH:mm:ss.fff} cdb exited; game_alive={1} observed={2:N1}s' -f $done, $alive, ($done - $attached).TotalSeconds)
if (Test-Path $Log) {
    Write-Output '--- cdb log tail ---'
    Get-Content $Log | Select-Object -Last 60
}