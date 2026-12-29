param([string]$Tag = '613q')
# 6.1.3 from its snapshot: unlock, a shell command, Safari, example.com typed in.
$p = (Resolve-Path "$PSScriptRoot\..\..\..").Path; $s = "$p\EXTERNAL\build\a5-work"; $env:TEST_APP = 'app'
$env:IOS_EMULATOR_ENGINE_ARGS = "-trace enable=bcm43xx_usb_link -trace enable=ipod_touch_sdio_log"
& "$PSScriptRoot\queue.ps1" -Device 613 -Tag $Tag -Seconds 60 -More '--internet', '--snapshot', 'booted', '--swipe', '0.15,0.9,0.95,0.9,6,0.6',
  '--request', '9', '{\"cmd\":\"shell\",\"command\":\"/sbin/mount\",\"sh\":false}', '--shot', '10', "$s\shots\$Tag-a.png",
  '--swipe', '0.62,0.9,0.62,0.9,18,0.1', '--tap', '0.35,0.12,26', '--send', '30', '{\"cmd\":\"type\",\"text\":\"example.co\"}',
  '--tap', '0.80,0.842,33', '--shot', '35', "$s\shots\$Tag-b.png", '--tap', '0.875,0.952,36', '--shot', '58', "$s\shots\$Tag-c.png"
