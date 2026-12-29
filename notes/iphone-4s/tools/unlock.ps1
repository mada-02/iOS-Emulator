param([string]$Device, [string]$Tag, [int]$Seconds = 110, [int]$At = 60, [string]$App = 'app', [string]$Trace = '')
# The lock screen test: a shot, a swipe to unlock, a shot, then the guest tools' and lockdown's answers.
$p = (Resolve-Path "$PSScriptRoot\..\..\..").Path; $s = "$p\EXTERNAL\build\a5-work"
$env:TEST_APP = $App; if ($Trace) { $env:IOS_EMULATOR_ENGINE_ARGS = $Trace }
& "$PSScriptRoot\queue.ps1" -Device $Device -Tag $Tag -Seconds $Seconds -More '--shot', "$At", "$s\shots\$Tag-a.png",
    '--swipe', "0.15,0.835,0.95,0.835,$($At + 10),0.6", '--shot', "$($At + 18)", "$s\shots\$Tag-b.png",
    '--request', "$($At + 20)", '{\"cmd\":\"info\"}', '--syslog', "$($At + 5)", "$s\log\$Tag-sys.txt"
