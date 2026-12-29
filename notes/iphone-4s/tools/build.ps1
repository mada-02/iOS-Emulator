param([string]$Steps, [string]$Log)
# build.sh steps, then the exit code and the first errors.
$p = (Resolve-Path "$PSScriptRoot\..\..\..").Path; $s = "$p\EXTERNAL\build\a5-work"; Set-Location "$PSScriptRoot\..\..\.."
& cmd /c "EXTERNAL\msys64\usr\bin\bash.exe EXTERNAL/build.sh $Steps > `"$s\$Log.log`" 2>&1"; "exit $LASTEXITCODE"
Select-String -Path "$s\$Log.log" -Pattern '(error|undefined reference)[:\[ ]' | Select-Object -First 12 | ForEach-Object { $_.Line.Substring(0,[math]::Min(260,$_.Line.Length)) }
