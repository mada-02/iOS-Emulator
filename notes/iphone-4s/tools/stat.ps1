param([string[]]$Records, [int]$Tail = 3, [string]$Grep = 'panic\(|SpringBoard\[|gles\] CoreAn|\[Activ|crash')
# Where each running test device is: log size, panics, telling lines and the last ones.
$p = (Resolve-Path "$PSScriptRoot\..\..\..").Path; $s = "$p\EXTERNAL\build\a5-work"
foreach ($r in $Records) {
    $l = Join-Path $s ("data\library\records\" + $r.PadRight(32, '0') + "\state\serial.log")
    if (-not (Test-Path $l)) { "### $r : no log yet"; continue }
    $t = @(Get-Content $l | Where-Object { $_.Trim() })
    $p = @($t | Select-String -Pattern 'panic\(').Count
    "### $r : $($t.Count) lines, $p panics"
    $t | Select-String -Pattern $Grep | Select-Object -Last 4 | ForEach-Object { '  > ' + $_.Line.Substring(0, [math]::Min(190, $_.Line.Length)) }
    $t | Select-Object -Last $Tail | ForEach-Object { '    ' + $_.Substring(0, [math]::Min(170, $_.Length)) }
    $o = "$s\shots\$r.out"
    if (Test-Path $o) { '  app: ' + (Get-Content $o | Select-Object -Last 1) }
}
exit 0
