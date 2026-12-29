# The app, into build\Test.
Set-Location "$PSScriptRoot\..\..\.."
$ms = & "${env:ProgramFiles(x86)}\Microsoft Visual Studio\Installer\vswhere.exe" -latest -prerelease -find "MSBuild\**\Bin\MSBuild.exe" | Select-Object -First 1
$o = & $ms iOS-Emulator.vcxproj -p:Configuration=Release -p:Platform=x64 "-p:OutDir=build\Test\" -v:minimal -nologo
$code = $LASTEXITCODE
$o | Select-String ': error|: warning|->' | Select-Object -First 8 | ForEach-Object { $_.Line.Substring(0, [math]::Min(220, $_.Line.Length)) }
"app build exit $code"
