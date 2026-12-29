param([string]$Name)
# A test app (app<Name>) with its own resources (res<Name>): everything built last.
$p = (Resolve-Path "$PSScriptRoot\..\..\..").Path; $s = "$p\EXTERNAL\build\a5-work"; & "$PSScriptRoot\res.ps1" -Name "res$Name" | Out-Null
New-Item -ItemType Directory -Force "$s\app$Name" | Out-Null
Copy-Item "$p\build\Test\iOS-Emulator.exe" "$s\app$Name\" -Force
if (-not (Test-Path "$s\app$Name\resources")) { New-Item -ItemType Junction -Path "$s\app$Name\resources" -Target "$s\res$Name" | Out-Null }
"app$Name ready"
