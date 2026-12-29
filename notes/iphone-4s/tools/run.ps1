param([string]$App = $(if ($env:TEST_APP) { $env:TEST_APP } else { "app" }), [string]$Device, [int]$Seconds = 50, [string]$Tag, [string[]]$More = @())
# A headless run of a test device in the real app; screenshots go to shots\<Tag>*.png
$p = (Resolve-Path "$PSScriptRoot\..\..\..").Path; $s = "$p\EXTERNAL\build\a5-work"; $env:IOS_EMULATOR_DATA = "$s\data"; New-Item -ItemType Directory -Force "$s\shots" | Out-Null
$env:Path = "$p\EXTERNAL\msys64\ucrt64\bin;$env:Path"
$a = @('--run',$Device,'--seconds',"$Seconds",'--screenshot',"$s\shots\$Tag.png") + $More
$p = Start-Process "$s\$App\iOS-Emulator.exe" -ArgumentList $a -NoNewWindow -PassThru -RedirectStandardOutput "$s\shots\$Tag.out" -RedirectStandardError "$s\shots\$Tag.err"
$p.WaitForExit(); "exit $($p.ExitCode)"
