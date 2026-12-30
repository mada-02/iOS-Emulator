param([string]$Device, [string]$Tag = "fps-$Device", [string]$App = 'appr', [string]$Snapshot = 'fps', [int]$Drags = 6,
      [ValidateSet('home', 'settings')][string]$Scene = 'home', [switch]$Prof, [string]$Sample = '', [string[]]$More = @())
# The frame rate while dragging back and forth, from a snapshot of the home screen (`fps`), in about 20 s.
#   home      drags between two pages of the home screen
#   settings  opens Settings from the first page and scrolls its list
# Not for comparisons, as they cost speed: -Prof prints the engine's own GL accounting, and
# -Sample <bin9 or another folder with a `cache`>:<build> says where the guest's CPUs were (prof.py).
$p = (Resolve-Path "$PSScriptRoot\..\..\..").Path; $s = "$p\EXTERNAL\build\a5-work"; $id = $Device.PadRight(32, '0')
$env:TEST_APP = $App; $env:LT_FRAME_PATH = "$s\log\$Tag.tsv"; $env:IT_GLES_PROF = $(if ($Prof) { '1' } else { '' })
Remove-Item $env:LT_FRAME_PATH -ErrorAction Ignore
$a = @('--snapshot', $Snapshot); $from = 7
if ($Sample) { $Drags += 8 }   # the sampler stops the guest over and over
if ($Scene -eq 'settings') { $a += '--swipe', '0.855,0.66,0.855,0.66,7,0.1'; $from = 13 }
for ($i = 0; $i -lt $Drags; $i++) {
    $x, $y = if ($Scene -eq 'home') { @('0.9,0.235', '0.1,0.235') } else { @('0.5,0.8', '0.5,0.25') }
    if ($i % 2) { $x, $y = $y, $x }
    $a += '--swipe', "$x,$y,$($from + $i * 0.01),1.0"
}
$end = $from + 1.4 * $Drags
$a += '--shot', "$($end + 0.5)", "$s\shots\$Tag-end.png"
if ($Sample) {
    $env:IOS_EMULATOR_ENGINE_ARGS = '-gdb tcp:127.0.0.1:1234'; $files, $build = $Sample.Split(':')
    $sampler = Start-Process python -PassThru -NoNewWindow -RedirectStandardOutput "$s\log\$Tag-prof.txt" -RedirectStandardError "$s\log\$Tag-prof.err" -ArgumentList `
        '-c', "`"import time,runpy,sys; time.sleep($($from + 2)); sys.argv=['prof.py','1234','8',r'$s\dec\$build\kernelcache.mach',r'$s\$files\cache']; runpy.run_path(r'$PSScriptRoot\prof.py')`""
}
& "$PSScriptRoot\queue.ps1" -Device $Device -Tag $Tag -Seconds ([int]$end + 2) -More ($a + $More)
Remove-Item Env:LT_FRAME_PATH, Env:IOS_EMULATOR_ENGINE_ARGS -ErrorAction Ignore
if ($Sample) { $sampler.WaitForExit(20000) | Out-Null; Get-Content "$s\log\$Tag-prof.txt"; Get-Content "$s\log\$Tag-prof.err" -Tail 5; return }
python -I "$PSScriptRoot\fps.py" "$s\log\$Tag.tsv" ($from + 0.5) ($end - 0.5)
if ($Prof) { Get-Content "$s\data\logs\worker-$($id.Substring(0,8)).log" | Select-String '\[gles\]' | Select-Object -Last 24 | ForEach-Object Line }
