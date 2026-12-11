# install_lp_holder.ps1 - start lp_holder at every boot (run ONCE, in an
# elevated PowerShell: right-click PowerShell > Run as administrator).
#
#   powershell -ExecutionPolicy Bypass -File scripts\install_lp_holder.ps1 [-Mib 256]
#   powershell -ExecutionPolicy Bypass -File scripts\install_lp_holder.ps1 -Remove
#
# Install: copies build\lp_holder.exe (run scripts/build.sh first) to
# C:\ProgramData\A1LargePagePool\ and registers the scheduled task
# "A1LargePagePool": at startup, as SYSTEM, on battery too, no time limit.
# After the next restart it holds -Mib MiB of 2 MiB pages and writes one
# line to C:\ProgramData\A1LargePagePool\status.txt ("OK ..." or "FAIL ...").
# Remove: stops and deletes the task (the memory is released at once) and
# deletes the folder. Nothing else on the system is changed.
param([int]$Mib = 256, [switch]$Remove)
$ErrorActionPreference = 'Stop'
$task = 'A1LargePagePool'
$dir = Join-Path $env:ProgramData 'A1LargePagePool'

$admin = ([Security.Principal.WindowsPrincipal][Security.Principal.WindowsIdentity]::GetCurrent()
         ).IsInRole([Security.Principal.WindowsBuiltInRole]::Administrator)
if (-not $admin) { Write-Error 'Run this from an elevated PowerShell (Run as administrator).' }

if ($Remove) {
    if (Get-ScheduledTask -TaskName $task -ErrorAction SilentlyContinue) {
        Stop-ScheduledTask -TaskName $task -ErrorAction SilentlyContinue
        Unregister-ScheduledTask -TaskName $task -Confirm:$false
    }
    Get-Process lp_holder -ErrorAction SilentlyContinue | Stop-Process -Force
    if (Test-Path $dir) { Remove-Item $dir -Recurse -Force }
    Write-Output "removed: task $task and $dir"
    exit 0
}

if ($Mib -lt 2 -or $Mib % 2) { Write-Error '-Mib must be an even number of at least 2' }
$exe = Join-Path $PSScriptRoot '..\build\lp_holder.exe'
if (-not (Test-Path $exe)) { Write-Error "missing $exe : run scripts/build.sh in Git Bash first" }
New-Item -ItemType Directory -Force -Path $dir | Out-Null
Copy-Item $exe (Join-Path $dir 'lp_holder.exe') -Force
$status = Join-Path $dir 'status.txt'
$action = New-ScheduledTaskAction -Execute (Join-Path $dir 'lp_holder.exe') `
    -Argument "--mib $Mib --status `"$status`""
$trigger = New-ScheduledTaskTrigger -AtStartup
$principal = New-ScheduledTaskPrincipal -UserId 'SYSTEM' -LogonType ServiceAccount -RunLevel Highest
$settings = New-ScheduledTaskSettingsSet -AllowStartIfOnBatteries -DontStopIfGoingOnBatteries `
    -ExecutionTimeLimit ([TimeSpan]::Zero) -StartWhenAvailable
Register-ScheduledTask -TaskName $task -Action $action -Trigger $trigger -Principal $principal `
    -Settings $settings -Force | Out-Null
Write-Output "installed: task $task holds $Mib MiB of 2 MiB pages from the next restart"
Write-Output "check after restarting: type $status"
