param([string]$Device, [string]$App = 'appr', [int]$At = 100, [string]$Slide = '0.15,0.835,0.95,0.835', [switch]$Trust, [switch]$Once, [string]$TrustAt = '0.29,0.62')
# Boots a test device for real, unlocks it at -At seconds and saves the snapshot `home`, which fps.ps1 starts from. (An
# older one is replaced.) -Trust answers "Trust This Computer?" (-TrustAt: its button). Check shots\home-<device>.png: it must show the home screen.
$p = (Resolve-Path "$PSScriptRoot\..\..\..").Path; $s = "$p\EXTERNAL\build\a5-work"; $env:TEST_APP = $App
$m = @('--send', "$At", '{\"cmd\":\"button\",\"button\":0,\"down\":true}', '--send', "$($At + 0.2)", '{\"cmd\":\"button\",\"button\":0,\"down\":false}',
       '--swipe', "$Slide,$($At + 3),0.6")
if (-not $Once) { $m += '--swipe', "$Slide,$($At + 7),0.6" }   # again: a busy PC can miss the first (-Once: where the slide would hold an icon)
if ($Trust) { $m += '--swipe', "$TrustAt,$TrustAt,$($At + 11),0.2", '--swipe', "$TrustAt,$TrustAt,$($At + 15),0.2" }
$m += '--shot', "$($At + 19)", "$s\shots\home-$Device.png", '--save-snapshot', "$($At + 20)", 'home'
& "$PSScriptRoot\queue.ps1" -Device $Device -Tag "home-$Device-run" -Seconds ($At + 27) -More $m
Get-Content "$s\shots\home-$Device-run.out" -Tail 3
