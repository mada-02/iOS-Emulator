param([string]$Id, [switch]$Jailbreak, [string]$Suffix = '', [string]$Resources = "$PSScriptRoot\..\..\..\resources")
# firmwarekit create for one catalog entry, in prep\<id>: the work folder is kept, and so is a failed device.
$p = (Resolve-Path "$PSScriptRoot\..\..\..").Path; $s = "$p\EXTERNAL\build\a5-work"
$e = (Get-Content "$Resources\firmware-catalog.json" -Raw | ConvertFrom-Json).entries | Where-Object id -eq $Id
$out = "$s\prep\$Id$Suffix"
if (Test-Path $out) { Remove-Item -Recurse -Force $out }
New-Item -ItemType Directory -Force $out, "$s\cache\$Id" | Out-Null
$env:LTM_QEMU_DYLIB = "$Resources\libqemu-arm.dll"; $env:LT_KEEP_WORK = '1'
$ipsw = "$s\ipsw", "$env:LOCALAPPDATA\iOS-Emulator\downloads" | ForEach-Object { "$_\$($e.product_type)_$($e.version)_$($e.build)_Restore.ipsw" } | Where-Object { Test-Path $_ } | Select-Object -First 1
$a = @('create','--catalog',"$Resources\firmware-catalog.json",'--id',$Id,'--ipsw',$ipsw,
       '--out',$out,'--guest-tools',"$Resources\guest-tools",'--cache',"$s\cache\$Id",'--language','en-US','--skip-setup')
if ($Jailbreak) { $a += '--jailbreak' }
$sw = [Diagnostics.Stopwatch]::StartNew()
$p = Start-Process "$Resources\firmwarekit.exe" -ArgumentList $a -PassThru -NoNewWindow -Wait -RedirectStandardOutput "$out.events" -RedirectStandardError "$out.log"
"$Id exit $($p.ExitCode) in $([int]$sw.Elapsed.TotalSeconds)s"
Get-Content "$out.log" -Tail 6
