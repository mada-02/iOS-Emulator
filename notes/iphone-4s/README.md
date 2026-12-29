# The iPhone 4S (A5): where it stands

Goal: every A5 device up to its last iOS, the iPhone 4S (`n94ap`, iOS 5.0 to 9.3.6) first. State as of 2026-12-29.

## What works

| iOS | Prepares | Starts | Touch | Clean shutdown | Wi-Fi |
| --- | --- | --- | --- | --- | --- |
| 5.0 (9A334) | yes | home screen | yes | yes | no (problem 3) |
| 5.1.1 (9B206) | yes | home screen | yes | yes | no (problem 3) |
| 6.1.3 (10B329) | yes | home screen | yes | yes | **yes**: Safari loaded example.com |
| 7.0 (11A465) | yes | lock screen | not checked | yes | no (problem 4) |
| 7.1.2 (11D257) | yes | home screen | yes | yes | not checked, likely problem 4 |
| 8.4.1 (12H321) | **no** (problem 1) | with older builds: SpringBoard restarted in a loop | - | - | - |
| 9.0 (13A344) | yes | never booted | - | - | - |
| 9.3.6 (13G37) | yes | with an older build: its interface, on the Trust question | yes (it woke) | no, with that build | not checked |

Also checked: save and restore on 6.1.3 (Wi-Fi included), 5.1.1 and 7.1.2; the shell and typing on 6.1.3. The binaries in
`resources/` were checked last on 6.1.3 and on the iPhone 4 with 7.1.2: with those exact files the 4S unlocked to its home screen with Wi-Fi, and the iPhone 4 reached its lock screen.

**Not checked:** jailbreaking with these changes (any version), the window (only `--run` was used), and every device other
than the 4S and the iPhone 4. The activation, Setup and guest tools code in firmwarekit is shared with those, and the
iPod touch 2G couldn't be prepared by hand because `firmwarekit` needs its boot ROM (the app downloads it: use `--prepare`).

## Open problems, in the order to take them

1. **8.4.1 panics in its install boot** (`kernel abort type 4: fault_addr=0x0`), about 6 s in. Just before, the engine
   says `processing error (periodic schedule, state 1011, 0 iTDs) - resetting ehci HC`. State 1011 is `EST_EXECUTE` in
   `hw/usb/hcd-ehci.c`: `ehci_execute` returned -1 for an interrupt transfer without printing why, which leaves two causes,
   a transfer over `BUFF_SIZE` or `usb_packet_map` failing (a buffer address that isn't RAM). QEMU then resets the
   controller behind the kernel's back. That this causes the panic is likely but not proven. Next: print the qTD at those two returns.
   The message is older than the Wi-Fi chip, but 8.4.1 did install before the chip was added. If the real fix takes long,
   hide `arm-io/usb-complex/usb-ehci/wlan` in the install boot only (`extra()` in `n94_recipe.rs`).
2. **9.3.6 with the new preparation hasn't been seen past its first-boot progress bar.** It was at about 88% when a 260 s run ended. It's slow: about 5 minutes for the
   first boot, over 2 for the next. Check that Setup's "Update Completed" page is gone, then the shell, typing and shutdown.
   The guest tools should now start on 8 and 9 (see launchd below), which was never confirmed on a running device.
3. **5.x Wi-Fi:** the chip connects, but the USB driver refuses its own first transfer (`allocateTDs returned error
   e00002e2`). In 5.0 that error means the endpoint's packet size is 0 (0x808aa340, from the queue head's bits 16-26).
   The caller passes it in, probably from the port's speed. Follow who calls the endpoint's constructor (0x808a92d0).
4. **7.x Wi-Fi:** the firmware loads, then `invalid interrupt header 0x1`. 6.1.3 wants the notification's first byte to be 1
   (`response_available` in `bcm43xx_usb.c`); 7.x wants something else. Read `validUsbHdr` in the 7.x kernel.
5. **Wrong checksums:** 5.0's SHA-1 in the catalog was wrong (Apple's own ETag matched the download), so the app would have
   refused it. It's fixed; the versions that were never downloaded could have the same fault.
6. Then the other versions, jailbreaking on 5 to 7, and the other A5s: iPad 2, iPod touch 5, iPad mini. The last two use
   a BCM4334 (USB `0a5c:bd1a`), which `bcm43xx_usb.c` could grow into.

## What was found and changed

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

Worth knowing: `resources/guest-tools/OpenGLES` was patched with iOS 9's extra names (`contrib/gles-public/add_names.py`), but
`armv7.itpack` still holds the old copy, and the guest package installs its own. Check which one ends up on a 9.x device.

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
tools\xr.py, kfn.py, dsc.py, xpcd.py                  kernels, the shared cache and launchd's list, disassembled
```

Test devices: 500 (5.0), 511 (5.1.1), 613 (6.1.3), 700 (7.0), 712 (7.1.2), 900 (9.0), 936 (9.3.6), 90712 (iPhone 4, 7.1.2).
841 is an incomplete 8.4.1 and must be prepared again. 511 and 712 were prepared by older builds.
