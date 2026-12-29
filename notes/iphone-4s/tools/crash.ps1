param([string]$Device, [string]$Process = 'SpringBoard', [string]$Folder = '/private/var/mobile/Library/Logs/CrashReporter', [int]$At = 85)
# Boots a test device, lists a folder and prints its newest file named after $Process. Run agentapp.ps1 first; iOS needs its guest tools.
$p = (Resolve-Path "$PSScriptRoot\..\..\..").Path; $s = "$p\EXTERNAL\build\a5-work"; $cat = "$s\appx\crashcat".Replace('\', '/')
$env:IOS_EMULATOR_DATA = "$s\data"; $id = $Device.PadRight(32, '0'); $out = "$s\log\crash-$Device.txt"
# Through a .cmd: PowerShell 5.1 mangles JSON with spaces.
@"
@"$s\appx\iOS-Emulator.exe" --run $id --seconds $($At + 25) --request $At "{\"cmd\":\"agent\",\"op\":\"put\",\"arg\":\"/private/var/tmp/crashcat 755\",\"from\":\"$cat\"}" --request $($At + 6) "{\"cmd\":\"shell\",\"sh\":false,\"command\":\"/private/var/tmp/crashcat $Folder $Process\"}"
"@ | Out-File "$s\log\crash.cmd" -Encoding ascii
& cmd /c "$s\log\crash.cmd" | ForEach-Object { $_.Replace('\n', "`n").Replace('\t', '  ').Replace('\"', '"') } | Out-File $out -Encoding utf8
$out; Get-Content $out -TotalCount 100
