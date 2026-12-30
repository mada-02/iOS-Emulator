param([string[]]$Ids, [int]$Pieces = 8)
# Downloads catalog IPSWs side by side into ipsw\, each in -Pieces ranges at once (Apple's servers can be slow per
# connection), then checks each SHA-1. A piece already whole is kept, so a stopped download goes on.
$p = (Resolve-Path "$PSScriptRoot\..\..\..").Path; $s = "$p\EXTERNAL\build\a5-work"
$dir = "$s\ipsw"; New-Item -ItemType Directory -Force $dir | Out-Null
$catalog = Get-Content "$p\resources\firmware-catalog.json" -Raw | ConvertFrom-Json
$jobs = foreach ($id in ($Ids -split ',')) {
    $e = $catalog.entries | Where-Object id -eq $id; $bytes = [long]$e.source.bytes
    $file = Join-Path $dir "$($e.product_type)_$($e.version)_$($e.build)_Restore.ipsw"
    $size = [long][math]::Ceiling($bytes / $Pieces); $parts = @()
    if (-not ((Test-Path $file) -and (Get-Item $file).Length -eq $bytes)) {
        $parts = foreach ($n in 0..($Pieces - 1)) {
            $from = $n * $size; $to = [math]::Min($bytes, $from + $size) - 1; $part = "$file.part$n"; $run = $null
            if (-not ((Test-Path $part) -and (Get-Item $part).Length -eq $to - $from + 1)) {
                $run = Start-Process curl.exe -ArgumentList '-sS', '-L', '--fail', '--retry', '5', '-r', "$from-$to", '-o', "`"$part`"", $e.source.url -PassThru -NoNewWindow
            }
            [pscustomobject]@{ File = $part; Process = $run }
        }
    }
    [pscustomobject]@{ Id = $id; File = $file; Sha1 = $e.source.sha1; Parts = $parts }
}
foreach ($j in $jobs) {
    $j.Parts | Where-Object Process | ForEach-Object { $_.Process.WaitForExit() }
    if ($j.Parts) {
        $out = [IO.File]::Create($j.File)
        foreach ($part in $j.Parts) { $in = [IO.File]::OpenRead($part.File); $in.CopyTo($out, 4MB); $in.Close() }
        $out.Close()
    }
    $ok = (Get-FileHash -Algorithm SHA1 $j.File).Hash.ToLower() -eq $j.Sha1
    if ($ok) { $j.Parts | ForEach-Object { Remove-Item $_.File } }
    "$($j.Id) sha1 ok=$ok"
}
