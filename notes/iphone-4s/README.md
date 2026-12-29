# The iPhone 4S (A5): where it stands

Goal: every A5 device up to its last iOS, the iPhone 4S (`n94ap`, iOS 5.0 to 9.3.6) first. State as of 2026-12-29.

## Where it was left (2026-12-29)

Everything is committed and pushed. 8.4.1 was the last thing finished; 9.3.6's guest tools (problem 1) are next. Nothing about
it has been tried yet. What is known:

- `serial.log` has no `it_boot` line on 9.3.6 at all, while 8.4.1, prepared the same way, has one ("it_boot: package 36").
- The preparation log says the job was added: "launchd's job cache: 3 jobs edited, 14 left out, added com.qemu.it-boot.plist,
  com.qemu.it-typein.plist", and "launchctl: from the restore ramdisk".
- SpringBoard's job, edited in the same list, does take effect, so launchd reads the list.
- So look at the job itself first: the entry as 9.x has it (`xpcd.py` on `bin9\cache`, and on a prepared device's cache), then
  whether 9.x starts `it_boot` and it dies early (a crash report, or launchd's own messages: `launchd` is in `bin9`).
- Without the agent there's no shell on 9.3.6. The "Trust This Computer?" question can be answered by tapping Trust (about
  0.29,0.62), after which `--syslog` and `info` should work.

## What works

| iOS | Prepares | Starts | Touch | Clean shutdown | Wi-Fi |
| --- | --- | --- | --- | --- | --- |
| 5.0 (9A334) | yes | home screen | yes | yes | yes |
| 5.1.1 (9B206) | yes | home screen | yes | yes | yes |
| 6.1.3 (10B329) | yes | home screen | yes | yes | yes: Safari loaded example.com |
| 7.0 (11A465) | yes | lock screen | not checked | yes | not checked: prepare it again first (boot argument) |
| 7.1.2 (11D257) | yes | home screen | yes | yes | yes: Safari loaded example.com |
| 8.4.1 (12H321) | yes | home screen | yes | yes | yes (an address; no page tried) |
| 9.0 (13A344) | yes | never booted | - | - | - |
| 9.3.6 (13G37) | yes | its interface, on Setup | yes | **no** (problem 1) | yes (an address) |

Also checked: save and restore on 6.1.3 (Wi-Fi included), 5.1.1 and 7.1.2; the shell on 6.1.3 and 8.4.1; typing on 6.1.3 and 7.1.2.
The binaries in `resources/` were checked last, without MSYS2 on PATH, on 6.1.3 (with a save and restore) and on the
iPhone 4 with 7.1.2; both unlocked to their home screens with Wi-Fi.

**Not checked:** jailbreaking with these changes (any version), the window (only `--run` was used), and every device other
than the 4S and the iPhone 4. The activation, Setup and guest tools code in firmwarekit is shared with those, and the
iPod touch 2G couldn't be prepared by hand because `firmwarekit` needs its boot ROM (the app downloads it: use `--prepare`).

## Open problems, in the order to take them

1. **9.3.6 doesn't start the guest tools:** no `it_boot` line in `serial.log`, though firmwarekit adds its job to launchd's
   list (`launchd_cache.rs`) and the same works on 8.4.1. So no shell, typing or clean shutdown. Compare the two lists
   with `xpcd.py`, then what 9.x's launchd wants of a job.
2. **9.3.6 still opens Setup** ("Hello", then "Update Completed") in spite of `ForceNoBuddy` and `SetupVersion` 10. The
   file on the device hasn't been read yet, which needs problem 1. 8.4.1, with the same keys, goes to its home screen.
3. **8.4.1's typing:** `ui.dump` says `it_typein` didn't answer. The Trust question was on screen at the time, so try
   again without it.
4. **"Trust This Computer?"** comes up on every new 8.x and 9.x device, and USB services wait for the answer.
5. **Wrong checksums:** 5.0's SHA-1 in the catalog was wrong (Apple's own ETag matched the download), so the app would have
   refused it. It's fixed; the versions that were never downloaded could have the same fault.
6. Then the other versions, jailbreaking on 5 to 7, and the other A5s: iPad 2, iPod touch 5, iPad mini. The last two use
   a BCM4334 (USB `0a5c:bd1a`), which `bcm43xx_usb.c` could grow into.

An interrupted first boot (iOS is still behind its progress bar) brings Setup back on 7.1.2. The first boot takes about 2
minutes there, and 5 to 6 on 8.4.1 and 9.3.6.
## What was found and changed

- **8.4.1's install panic:** iOS 8 keeps placeholders in the EHCI's periodic list, queue heads with no microframe to run
  in (S-mask 0) and no transfer. QEMU ran them, reading the "transfer" from address 0 (`hcd-ehci.c`).
- **SpringBoard on 8.x and 9.x:** firmwarekit sent its output to `/dev/console`, which 8.x's launchd opens as `mobile` and
  may not (exit code 78). Then it aborted in CoreImage: our `EAGLContext` had no `setDebugLabel:`. `add_methods.py` adds
  methods to the built `OpenGLES`, and iOS 8 and 9 now get that build instead of the one in `armv7.itpack`.
- **5.x's Wi-Fi:** its USB driver keeps its lists in the SRAM's last 64 KiB, which wasn't there (`n94.c`); it offers 16 KiB for
  an answer, over QEMU's limit (`usb.h`); and it waits for the chip after pulsing its reset, which the PMU model
  missed (registers 0x61 on, `s5l8940_d1881.c`).
- **7.x's Wi-Fi and later:** the driver frames USB traffic in a newer header unless `wlan.hsic.oldfw=1` is in the boot
  arguments, and holds every frame for flow control credits unless the chip refuses the `tlv` command.
- **launchd on 8 and 9** takes its jobs from a property list inside the dyld shared cache (`xpcd_cache.dylib`), so nothing
  firmwarekit put in `/System/Library/LaunchDaemons` ran: no guest tools, no SpringBoard settings. `launchd_cache.rs`
  rewrites that list. iOS 9 also has no `launchctl` on its system volume; its restore ramdisk does.
- **Two cores broke the graphics path.** `guest-gles.c` and the GL thread's queue assumed one CPU, and two threads drawing
  at once froze the phone for good. One lock now covers a guest GL call.
- **Wi-Fi:** `bcm43xx_usb.c` is the chip's USB half (boot ROM, firmware download, CDC commands, BDC frames), written from
  the 6.1.3 driver. The firmware half is `ipod_touch_sdio.c`'s, through its `usb_send` hook.
- **Killing the engine could ruin the data volume:** the NAND overlay's bookkeeping was only in memory. It's now flushed
  after each command (`nand_flush` in `s5l8940_iop.c`).
- **Interrupts and watchdog (7.x to 9.x):** the timer gate and self-masking IPIs in `s5l8940_aic.c`, the watchdog's one-shot
  interrupt in `s5l8930_pmgr.c`, and `wdt=-1`, since the first boot outlasts launchd's two-minute limit.
- **Device tree and boot image:** CPU states iBoot fills in, the NAND partition table's version (0 on 5.x, 1 after), and
  the camera's processor hidden, because its driver waited 10 s for it several times a boot.
- **Activation** knows 8.x's and 9.x's activation daemons. **Setup** needs `SetupVersion` 7 on 8.4.1 and 10 on 9.3.6.
- iOS 7 and later may ask "Trust This Computer?". The app now says so instead of "Pairing dialog response pending".

Worth knowing: `hsic-debug=0xffff hsic-debug-wlan=0xffff` in the boot arguments makes 5.x's kernel log each step of the chip's
USB port. On 8.x, `launchctl print system/<job>` (a `shell` request with `"sh":false`) says why a job doesn't start.
Crash reports are in `/private/var/mobile/Library/Logs/CrashReporter`: `crash.ps1` prints the newest, and `sel.py` names the
selectors used at its addresses.

## Testing

`tools/` holds the scripts. They keep everything in `EXTERNAL/build/a5-work/` (git-ignored), which has the prepared test
devices, the downloaded firmware and the decrypted kernels. Don't delete it with `EXTERNAL/build`.

```
tools\app.ps1                                         builds the app into build\Test
tools\build.ps1 -Steps "engine firmwarekit" -Log b    runs build.sh steps and prints the errors
tools\mkapp.ps1 -Name 1                               app1: that build with its own resources folder
tools\regprep.ps1 -Resources res1 -Jobs n94ap-12H321=841     prepares firmwares as test devices (id=record)
tools\unlock.ps1 -Device 613 -Tag t -App app1         boots, unlocks, takes shots\t-a.png and t-b.png, reads the info
tools\fresh.ps1 -Record 936 -Seconds 300 -Every 60    a first boot with regular screenshots
tools\now.ps1, stat.ps1                               what's running; how far a device's kernel log is
tools\prof.py, gdb.py                                 sample a guest started with -gdb (IOS_EMULATOR_ENGINE_ARGS)
tools\bp.py                                           breakpoints in the guest: arguments, stack and callers (-gdb ... -S)
tools\replay.ps1 -Id n94ap-12H321 -Resources res1     a failed preparation's install boot again, with the engine's trace events
tools\agentapp.ps1, then crash.ps1 -Device 841        a throwaway app with raw agent requests; iOS's newest crash report
tools\xr.py, kfn.py, dsc.py, xpcd.py                  kernels, the shared cache and launchd's list, disassembled
tools\sel.py, objc.py                                 selectors at a crash's addresses; the EAGL classes' methods, ours or Apple's
```

Test devices: 500 (5.0), 511 (5.1.1), 613 (6.1.3), 700 (7.0), 712 (7.1.2), 841 (8.4.1), 900 (9.0), 936 (9.3.6), 90712 (iPhone 4,
7.1.2). 712, 841 and 936 are from the current build; 700 and 900 must be prepared again (boot argument, SpringBoard's job).

What cost time, so that it doesn't again:

- **One run per device.** A second one, or `fresh.ps1`'s emptying of `state\`, while the first is still stopping ruins the state.
  `queue.ps1` and `fresh.ps1` wait for it.
- **Times in a script stretch** when preparations or other devices run beside it: two devices are fine, but add 20 to 30 s to
  taps and requests. A black screenshot is usually the display asleep, not a failure: press Home first.
- **The Home button is a number:** `--send 85 "{\"cmd\":\"button\",\"button\":0,\"down\":true}"`, then `false`. "home" is ignored.
- `Start-Process` breaks JSON with spaces: write the command line into a `.cmd` file, as `crash.ps1` does.
- In Safari on 7.x, `type` with `\n` doesn't submit: tap Go (0.91,0.95).
- Test with the files in `resources\` and without MSYS2 on PATH, as a user has them (`appr` in a5-work is such an app).
- Commits need an identity, which this PC's git doesn't have: take the last commit's (`git log -1 --format='%an'` and `'%ae'`) into
  `GIT_AUTHOR_NAME`, `GIT_AUTHOR_EMAIL` and the two `GIT_COMMITTER_` ones.

`a5-work\app1` to `app10` and `res1` to `res10` are old test builds and can go; `app`, `appr`, `appx`, `data`, `ipsw`, `cache`, `dec`,
`bin8` and `bin9` (parts of 8.4.1's and 9.3.6's systems, their shared caches among them) are still of use.
