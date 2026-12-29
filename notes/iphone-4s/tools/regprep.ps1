param([string]$Resources, [string[]]$Jobs)
# Prepares firmwares (id=record) two at a time and puts the ones that worked in the test library.
$p = (Resolve-Path "$PSScriptRoot\..\..\..").Path; $s = "$p\EXTERNAL\build\a5-work"; $run = @()
foreach ($j in ($Jobs -split ',')) {
    $id, $record = $j.Split('=')
    while (@($run | Where-Object { -not $_.HasExited }).Count -ge 2) { Start-Sleep 1 }
    $c = "& '$PSScriptRoot\prep.ps1' -Id $id -Resources '$s\$Resources' *> '$s\log\prep-$record.txt'; if ((Get-Content '$s\log\prep-$record.txt' -Raw) -match '(?m)^\S+ exit 0 in') { & '$PSScriptRoot\adopt.ps1' -Id $id -Record $record *>> '$s\log\prep-$record.txt' }"
    $run += Start-Process powershell -WindowStyle Hidden -PassThru -ArgumentList '-NoProfile','-ExecutionPolicy','Bypass','-Command',$c
}
