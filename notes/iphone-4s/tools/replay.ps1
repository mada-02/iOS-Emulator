param([string]$Id, [string]$Resources, [string[]]$Events = @('usb_ehci_reset', 'usb_ehci_opreg_write', 'bcm43xx_*'), [int]$Limit = 25)
# Boots a failed preparation's install image again (prep.ps1 keeps it) with the engine's trace events: log\replay.txt, log\replay-serial.txt.
$p = (Resolve-Path "$PSScriptRoot\..\..\..").Path; $s = "$p\EXTERNAL\build\a5-work"; $d = "$s\prep\$Id"; $serial = "$s\log\replay-serial.txt"
if (-not (Test-Path "$d\work\kboot-install.bin")) { throw "no failed preparation in $d" }
$machine = @{ n94ap = 'iPhone-4S'; k93ap = 'iPad-2' }[$Id.Split('-')[0]]
$env:LTM_QEMU_DYLIB = "$s\$Resources\libqemu-arm.dll"; $Events | Out-File "$s\log\events.txt" -Encoding ascii; Remove-Item $serial -ErrorAction Ignore
$a = 'oneshot', 'LightTouchMac', '-M', "$machine,kboot=$d\work\kboot-install.bin,nand=$d\nand", '-smp', '1', '-display', 'none', '-monitor', 'none',
     '-no-reboot', '-audio', 'driver=none', '-serial', "file:$serial", '-trace', "events=$s\log\events.txt", '-msg', 'timestamp=on'
$q = Start-Process "$s\$Resources\firmwarekit.exe" -ArgumentList $a -PassThru -NoNewWindow -RedirectStandardError "$s\log\replay.txt" -RedirectStandardOutput "$s\log\replay.out"
$w = [Diagnostics.Stopwatch]::StartNew()
while (-not $q.HasExited -and $w.Elapsed.TotalSeconds -lt $Limit) {
    Start-Sleep -Milliseconds 250
    if ((Test-Path $serial) -and (Select-String -Path $serial -Pattern 'panic\(|it_install: done' -Quiet)) { Start-Sleep 1; break }
}
if (-not $q.HasExited) { Stop-Process -Id $q.Id }
Get-Content "$s\log\replay.txt" -Tail 40
Select-String -Path $serial -Pattern 'panic\(|it_install:' | Select-Object -Last 5 | ForEach-Object { $_.Line }
