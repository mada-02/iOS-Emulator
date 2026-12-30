# The iPhone 4S (A5): where it stands

Goal: every A5 device up to its last iOS, the iPhone 4S (`n94ap`, iOS 5.0 to 9.3.6) first. State as of 2026-12-29.

## Where it was left (2026-12-29, framerate and jailbreak session)

The home screen was slow because **CoreAnimation flushed its whole 640x960 display surface back from the GPU at every
`glFlush`** (14 a frame on 9.3.6). A new **deferred-scanout** path (`gles-host-scanout.c.inc`) leaves the panel's surfaces
on the GPU and copies back only the one the display will show, once a frame, on the GL thread. Measured on a quiet PC, one
drag, with and without it (`LT_SCANOUT_DEFER=off`):

- **8.4.1: 3.4 fps -> 42 fps.** The headline result; fully verified, the device boots and measures clean.
- **9.3.6: ~10 -> ~12 fps.** Smaller: 9.3.6's compositor has a second heavy path still to find (its `glFlush` own-time is
  huge, see `tools/fps.ps1 -Prof` / `LT_GL_THREAD_LOG`). Measured from a `home` snapshot of a good boot.

Also: **9.3.6 was drawing entirely in software** until this session — iOS 9's dyld honours the cache-override switch only
for a *development* shared cache, so Apple's OpenGLES loaded instead of ours. Fixed by patching dyld's cache-type test
(`take_any_cache_for_development`), not the cache itself. And **`--swipe` was capped at ~21 moves/s**, so no measurement
above 21 fps was possible before; it now drives the finger at 60 Hz (`src/main.cpp`).

**Top open problem: the 9.3.6 intermittent second-boot hang (problem 1).** Precisely root-caused this session but not
fixed. The headline framerate work and the dyld/software-render fix are solid and shippable.

This session rebuilt the engine and firmwarekit and ran `build.sh install`, so a new `EngineVersion()` **breaks old save
states** (expected). Devices prepared this session: 970 (9.3.6), 850 (8.4.1); jailbroken 614 (6.1.3), 713 (7.1.2).

## What works

| iOS | Prepares | Starts | Touch | Clean shutdown | Wi-Fi | GL CoreAnimation | Jailbreak |
| --- | --- | --- | --- | --- | --- | --- | --- |
| 5.0 (9A334) | yes | home screen | yes | yes | yes | - | not tried |
| 5.1.1 (9B206) | yes | home screen | yes | yes | yes | - | not tried |
| 6.1.3 (10B329) | yes | home screen | yes | yes | yes | yes | **yes, verified** |
| 7.0 (11A465) | yes | lock screen | not checked | yes | not checked | - | not tried |
| 7.1.2 (11D257) | yes | home screen | yes | yes | yes | yes | boots; Cydia/Substrate not yet checked |
| 8.4.1 (12H321) | yes | home screen | yes | yes | yes | **yes, 42 fps** | no (kernel patches don't fit 8.x) |
| 9.0 (13A344) | yes | never booted | - | - | - | - | - |
| 9.3.6 (13G37) | yes | home screen* | yes | yes | yes | yes (~12 fps) | no (kernel patches don't fit 9.x) |

*9.3.6's first boot reaches the home screen; its **second** boot hangs intermittently (problem 1). The GL column means
CoreAnimation composites through the host GPU (was software before this session on 8.x/9.x).

**Framerate (this session):** the deferred-scanout fix verified on 8.4.1 (3.4 -> 42 fps) and on 9.3.6 from a snapshot
(~10 -> ~12). Measure with `tools/fps.ps1` from a `home` snapshot; A/B with `LT_SCANOUT_DEFER=off`. 6.1.3 was already fast
(no GPU compositing path like 8/9's).

**Jailbreak (this session):** 6.1.3 fully verified (Cydia, 116 dpkg packages, MobileSubstrate loaded, AFC2, writable
root, respring-survived -- `tools/jb.py`). 7.1.2 prepared jailbroken and boots (sandbox + rootfs kernel patches both fit).
8.x/9.x: the sandbox patch's `bad opcode` string is present but the rootfs-remount pattern differs; **new kernel patches
are the remaining jailbreak work.** `tools/jbfit.py` checks the patch patterns against a kernel.

**Not checked:** installing an app on 8.x/9.x, the window (only `--run` used), devices other than the 4S/iPhone 4.

## Open problems, in the order to take them

1. **9.3.6's second boot hangs intermittently (the headline open problem).** The *first* boot of a freshly prepared 9.3.6
   reaches the home screen; a *second* boot from the populated `state\` often stays at the Apple logo. Root-caused this
   session: **SpringBoard (pid 45) and backboardd (pid 60) lose `CS_VALID`** when they touch page +0 (the Mach-O header) of
   `/System/Library/Caches/com.apple.xpcd/xpcd_cache.dylib` inside the dyld shared cache -- they lose their entitlements with
   it, and SpringBoard then waits forever for `tccd` to answer a permission prompt it should be entitled to show
   (`TCCAccessRequest`; mediaserverd also crashes). The cause: **firmwarekit edits the shared cache
   (`launchd_cache::update`, the AppSync `MISValidateSignature` patch, the dyld override) but never re-signs it**, so the
   edited pages' hashes no longer match the cache's one code-signature region. `cs_enforcement_disable=1` keeps most
   processes alive, but a lost `CS_VALID` still strips entitlements. Our guest OpenGLES walks every image's header, which is
   what makes SpringBoard/backboardd fault page +0. The guest tools walk the header; the cache is edited: one of those has to
   give.
   - This session's `launchd_cache::update` padding (keep the job-list section's exact byte length, don't rewrite the section
     header's size field) reduced the changed pages but **did not fix +0** -- the header page still differs for a reason
     other than the size field. The proper fix is to **re-sign the shared cache's CodeDirectory for the pages firmwarekit
     changes** (firmwarekit has the cache bytes; `shared_cache.rs` has no signing code today), or to stop the guest tools from
     touching the edited images' headers.
   - It is **pre-existing**, not a regression: devices prepared before this session (936/939, and 961/962 from the older
     firmwarekit) show the same two pages invalidated. Tools: `tools/badpages.py` / `tools/badpages.ps1` trace every
     invalidated page by process over a boot; `tools/cscheck.py` checks a Mach-O's own page hashes (all guest tools pass, so
     the problem is the cache, not what we install).
2. **A kernel panic on 9.3.6,** once in six first boots: `vm_page_check_pageable_safe: trying to add page from compressor
   object`, 3.5 minutes in. A kernel thread touched compressor memory with no page behind it; why isn't known. iOS restarted
   and went on. Catch it with a breakpoint on `panic` (0x80020ec0), `bp.py`.
3. **"Trust This Computer?"** comes up on every new 8.x and 9.x device, and USB services wait for the answer. A quick `--tap`
   doesn't press Trust: hold it, `--swipe 0.29,0.62,0.29,0.62,<t>,0.2` (homesnap.ps1 -Trust, jb.py and fps.ps1 do this).
4. **Finish 9.3.6's framerate.** 8.4.1 reaches 42 fps; 9.3.6 only ~12. Its `glFlush` own-time dominates (`LT_GL_THREAD_LOG`):
   find the second compositor path. Suspects still open: iOS 9's blur, `it_typein` polling every process every 25 ms, the
   guest GL call lock (`gles_call_lock`), indexing after the first boot.
5. **8.x/9.x jailbreak kernel patches** (`sandbox_patch.rs` rootfs pattern, `k48_recipe::jailbreak_kernel`): the 8.4.1/9.3.6
   kernels keep the `bad opcode` sandbox string but the rootfs-remount byte pattern differs. Then jailbreaking on 5.x, and
   the other A5s: iPad 2, iPod touch 5, iPad mini (the last two a BCM4334, USB `0a5c:bd1a`, for `bcm43xx_usb.c`).
6. **Wrong checksums:** 5.0's catalog SHA-1 was wrong; fixed, but untested downloads could share the fault.

Apart from the 4S, an idea the user asked about: an old iPod look for the window. It needs no Qt: ImGui can draw it (a small
theme file with a glossy bar, list rows and a title bar). Not started; ask first whether the sidebar changes too.

An interrupted first boot (iOS is still behind its progress bar) brings Setup back on 7.1.2. The first boot takes about 2
minutes there, and 5 to 6 on 8.4.1 and 9.3.6.

## What was found and changed

This session (framerate, software-render, jailbreak):

- **Deferred scanout (`gles-host-scanout.c.inc`, new):** CoreAnimation renders into the surface the display scans out and
  `glFlush`es it many times a frame; each flush copied the whole 640x960 surface back from the GPU (half the wall time). The
  display now names the surfaces it scans (`gles_scanout_hook`, from `s5l8930_display.c`'s latch, without the BQL), a flush
  leaves those on the GPU (`gles_surface_flush` -> `scanout_defer`), and the latch that shows one waits for its copy on the GL
  thread. 8.4.1: 3.4 -> 42 fps. `LT_SCANOUT_DEFER=off` for A/B. Needs the GL thread (`LT_GL_THREAD`).
- **9.3.6 drew in software:** iOS 9's dyld obeys `enable-dylibs-to-override-cache` only for a *development* shared cache, so
  Apple's OpenGLES loaded, found no GPU, and composited on the CPU. `system_edits::take_any_cache_for_development` patches
  dyld's cache-type test (`ldrd r0,r1,[r0,#0x68]; orrs r0,r1` -> answer "development"; 3 sites on 9.x, none on 8.x) instead of
  editing the cache's own type byte, which would (see problem 1) break every process's page hash. Replaces the earlier
  attempt that edited the cache byte and caused a worse hang.
- **`--swipe` paced at 60 moves/s** (`src/main.cpp`), with `timeBeginPeriod(1)`; it was 25/s, capping every drag at ~21 fps.
- **Snapshot GL surfaces keep their page lists** (`gles-host-snapshot.c.inc`, SNAP_VERSION 5): a restored surface was
  untracked until its next bind, so the panel's surface (bound once) was copied back at every flush through a possibly
  read-only mapping. Also `gles_surface_resolve` now retries the page map when the walk just misses a page the other core
  mapped, instead of giving the surface up for good.
- **`launchd_cache::update` keeps the job-list section's exact byte length** (`padded`, keeps zeros between the plist's
  objects and its offset table) instead of shrinking it and rewriting the section-header size field. Reduces the shared-cache
  pages it changes -- a partial step toward problem 1, not a fix.
- **GL timing instrumentation:** `LT_GL_THREAD_LOG` now reports on flush/finish too (not only present, which the 4S never
  calls) and prints per-surface readback totals; `gles-host.c` counts writeback time per surface size.

Earlier work:

- **iOS 9 refuses daemons Apple didn't list:** its launchd runs a job only if the jetsam properties
  (`com.apple.jetsamproperties.N94.plist`, also in launchd's list) mark it `ExecuteAllowed`, and the `Global` entry, for
  the ones not listed, says no. Nothing is logged. `launchd_cache.rs` sets it to yes, which covers `it_boot`, the agent it
  loads and daemons added later. It keeps `Override`'s `Global` limits (5 MB while inactive) for them.
- **9.3.6 opened Setup because it wasn't activated:** SpringBoard asks `BYSetupAssistantNeedsToRun` (`ForceNoBuddy`), then
  `brickedDevice`. `activation.c` changed the second of two branches in `mobileactivationd`, which the first jumps over. Its
  log, `/private/var/mobile/Library/Logs/mobileactivationd/mobileactivationd.log.0`, says `Activation State: ...`.
- **9.x's launchd takes `DYLD_` variables out of a job's environment** before dyld sees them (`launchctl print
  system/com.apple.SpringBoard` shows what is left). `refused_prefix` changes the one string it compares them with.
- **8.x and 9.x ignored `DYLD_INSERT_LIBRARIES` everywhere:** dyld drops it from programs with `CS_ENFORCEMENT` (0x1000 in
  `csops`' flags) and no get-task-allow, which is all of them, whatever the boot arguments. So neither typing nor AppSync
  loaded. `allow_inserted_libraries` (`system_edits.rs`) changes the one constant in dyld and signs it again.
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

Worth knowing: launchd starts `RunAtLoad` jobs only once nothing holds it in on-demand mode (`launchctl print system`, `on-demand
count`); in `serial.log`, `[HPark] RcMgr::AddFirmware` (the audio daemon) marks that moment, and `it_boot` follows it.
`hsic-debug=0xffff hsic-debug-wlan=0xffff` in the boot arguments makes 5.x's kernel log each step of the chip's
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
tools\macho.py                                        a stripped program (launchd, dyld, SpringBoard) with its strings and imports named
tools\sel.py, objc.py                                 selectors at a crash's addresses; the EAGL classes' methods, ours or Apple's
```

Added this session:

```
tools\fps.ps1 -Device 940 [-Scene settings] [-Prof]   frame rate of a drag from the `fps`/`home` snapshot (~20 s). -Prof
                                                      and LT_GL_THREAD_LOG print GL timing; -Sample bin9:13G37 samples CPUs
tools\fps.py                                          reads an LT_FRAME_PATH trace: per-second and gap stats (fps.ps1 calls it)
tools\homesnap.ps1 -Device 940 -Trust                 real boot, unlock (answers Trust), saves the `home` snapshot fps.ps1 uses
tools\boots.ps1 -Runs "961:app21,962:app22"           real boots side by side, screenshots in a row (A/B across builds)
tools\jb.py 614 [app] [snapshot]                       is a jailbroken device whole? Cydia, dpkg, Substrate, root, AFC2
tools\ask.py 940 app snapshot [@t] "cmd..."            send shell/JSON requests to a snapshot and print replies (quotes JSON right)
tools\badpages.py / badpages.ps1                       pages that cost a 9.3.6 process its CS_VALID, by process (problem 1)
tools\cscheck.py FILE...                               are a Mach-O's own signed page hashes right? (every fat slice)
tools\symb.py cache report.ips                          an iOS crash report's threads named from the shared cache
tools\ksym.py / kdis.py kernel                          a decrypted kernel's symbols / Thumb disassembly from an address
tools\cxr.py cache image addr...                        shared-cache code that makes or calls an address (movw/movt/add pc, bl)
tools\jbfit.py kernel...                               do the jailbreak kernel patch patterns (sandbox, rootfs) fit?
```

Not for comparisons: `-Prof`, `LT_GL_THREAD_LOG` and the samplers all cost speed. A/B with `LT_SCANOUT_DEFER=off`.

Test devices: 613 (6.1.3), 712/842/940 (older build), 614 (6.1.3 jailbroken), 713 (7.1.2 jailbroken), 850 (8.4.1, this
build), 970 (9.3.6, this build). `home` snapshots on 613/842/940/950/970/850 start fps.ps1 at the home screen; `booted`/`good`
are lock-screen snapshots. 936-939, 950-962 and app1-app20/res1-res20 are throwaways from this session's bisection and can go;
app22/res22 is the current build. Prepare with `app22`.

What cost time, so that it doesn't again:

- **One emulator at a time** on this 12 GB PC when a browser is open: two at once ran it out of memory. From a snapshot, send
  nothing for about 9 s, press Home (the display sleeps), then swipe, and give the guest agent 25 s.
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

`a5-work\app1` to `app14` and `res1` to `res14` are old test builds and can go; `app`, `appr`, `appx`, `data`, `ipsw`, `cache`, `dec`,
`bin8` and `bin9` (parts of 8.4.1's and 9.3.6's systems, their shared caches among them) are still of use.
