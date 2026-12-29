param([string]$Id, [string]$Record)
$Record = $Record.PadRight(32,'0')   # the USB helper takes only a 32-digit id
# Puts a finished prep\<Id> into my test library as record <Record> (a fresh state).
$p = (Resolve-Path "$PSScriptRoot\..\..\..").Path; $s = "$p\EXTERNAL\build\a5-work"; $r = "$s\data\library\records\$Record"
while (Get-CimInstance Win32_Process -Filter "Name='iOS-Emulator.exe'" | Where-Object { $_.CommandLine -match $Record }) { Start-Sleep 1 }
if (Test-Path $r) { Remove-Item -Recurse -Force $r -ErrorAction Stop }
New-Item -ItemType Directory -Force $r, "$r\state" | Out-Null
Move-Item "$s\prep\$Id" "$r\base"
if (Test-Path "$r\base\work") { Remove-Item -Recurse -Force "$r\base\work" }
$sha = (Get-FileHash "$r\base\device.lock.json").Hash.ToLower()
[IO.File]::WriteAllText("$r\record.json", (@{base_sha256=$sha; board=$Id.Split('-')[0]; build=$Id.Split('-')[1]; id=$Record; name="$($Id.Split('-')[0]) $($Id.Split('-')[1])"; schema=1} | ConvertTo-Json -Compress))
"$Record ready"
