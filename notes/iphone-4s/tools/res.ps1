param([string]$Name)
# resources for a test app: the repository's, with everything EXTERNAL\build.sh built last.
$p = (Resolve-Path "$PSScriptRoot\..\..\..").Path; $s = "$p\EXTERNAL\build\a5-work"; $to = "$s\$Name"; $b = "$p\EXTERNAL\build"
New-Item -ItemType Directory -Force $to | Out-Null
Copy-Item "$p\resources\*" $to -Recurse -Force
Copy-Item "$b\dll\libqemu-arm.dll", "$b\prefix\bin\*.dll", "$p\EXTERNAL\rust\target\x86_64-pc-windows-gnu\release\firmwarekit.exe" $to -Force
Copy-Item "$b\helpers\it_install" "$to\guest-tools\it_install-n94" -Force
Copy-Item "$b\helpers\it_keybag" "$to\guest-tools\it_keybag-n94" -Force
"$to ready"
