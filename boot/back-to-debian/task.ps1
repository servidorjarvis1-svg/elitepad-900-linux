$a = New-ScheduledTaskAction -Execute 'C:\Windows\System32\cmd.exe' -Argument '/c C:\ubuntu\friday-dev\a-debian.cmd'
$t = New-ScheduledTaskTrigger -AtStartup
$p = New-ScheduledTaskPrincipal -UserId 'SYSTEM' -LogonType ServiceAccount -RunLevel Highest
$s = New-ScheduledTaskSettingsSet -AllowStartIfOnBatteries -DontStopIfGoingOnBatteries -ExecutionTimeLimit (New-TimeSpan -Minutes 5)
Register-ScheduledTask -TaskName 'Back to Debian' -Action $a -Trigger $t -Principal $p -Settings $s -Force | Out-Null
$x = Get-ScheduledTask -TaskName 'Back to Debian'
"tarea: $($x.State) usuario $($x.Principal.UserId) bateria-no-impide $(-not $x.Settings.DisallowStartIfOnBatteries)"
