param([string[]]$Ids)
# Downloads catalog IPSWs side by side into ipsw\, then checks each SHA-1.
$p = (Resolve-Path "$PSScriptRoot\..\..\..").Path; $s = "$p\EXTERNAL\build\a5-work"
$dir = "$s\ipsw"; New-Item -ItemType Directory -Force $dir | Out-Null
$catalog = Get-Content "$p\resources\firmware-catalog.json" -Raw | ConvertFrom-Json
$jobs = foreach ($id in $Ids) {
    $e = $catalog.entries | Where-Object id -eq $id
    $name = "$($e.product_type)_$($e.version)_$($e.build)_Restore.ipsw"
    $file = Join-Path $dir $name
    $p = $null
    if (-not ((Test-Path $file) -and (Get-Item $file).Length -eq $e.source.bytes)) {
        $p = Start-Process curl.exe -ArgumentList '-sS','-L','--fail','--retry','5','-C','-','-o',"`"$file`"",$e.source.url -PassThru -NoNewWindow
    }
    [pscustomobject]@{ Id = $id; File = $file; Sha1 = $e.source.sha1; Process = $p }
}
foreach ($j in $jobs) {
    if ($j.Process) { $j.Process.WaitForExit() }
    $h = (Get-FileHash -Algorithm SHA1 $j.File).Hash.ToLower()
    "$($j.Id) sha1 ok=$($h -eq $j.Sha1)"
}
