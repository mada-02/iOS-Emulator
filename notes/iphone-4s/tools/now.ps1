# Everything under way at a glance: the time, running devices and their last line, preparations, new screenshots.
$p = (Resolve-Path "$PSScriptRoot\..\..\..").Path; $s = "$p\EXTERNAL\build\a5-work"; $now = Get-Date; $now.ToString('T')
Get-CimInstance Win32_Process -Filter "Name='iOS-Emulator.exe'" | Where-Object { $_.CommandLine -match '--run' } | ForEach-Object {
    $tag = [regex]::Match($_.CommandLine, 'shots\\([^\\ "]+)\.png').Groups[1].Value
    "run $tag for $([int]($now - $_.CreationDate).TotalSeconds) s: $(Get-Content "$s\shots\$tag.out" -Tail 1 | ForEach-Object { $_ -replace '.*shots\\', 'saved ' })" }
Get-CimInstance Win32_Process -Filter "Name='firmwarekit.exe'" | ForEach-Object { $id = [regex]::Match($_.CommandLine, '--id (\S+)').Groups[1].Value
    if ($id) { "prep $id for $([int]($now - $_.CreationDate).TotalSeconds) s: $((Get-Content "$s\prep\$id.events" -Tail 1 -Encoding UTF8) -replace '[{}"]', '')" } }
Get-ChildItem "$s\log\prep-*.txt" | Where-Object LastWriteTime -gt $now.AddMinutes(-20) | ForEach-Object { $t = Get-Content $_.FullName; if ($t) { "$($_.BaseName): $(@($t)[0]) | $(@($t)[-1])" } }
"new shots: " + ((Get-ChildItem "$s\shots\*.png" | Where-Object LastWriteTime -gt $now.AddMinutes(-3) | Sort-Object LastWriteTime | ForEach-Object { $_.BaseName }) -join ' ')
