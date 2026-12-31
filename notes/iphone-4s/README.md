# The iPhone 4S (A5): where it stands

Goal: every A5 device up to its last iOS, the iPhone 4S (`n94ap`, iOS 5.0 to 9.3.6) first. State as of 2026-12-29.

**Next: `../other-a5/README.md`.** The two problems the 4S shared with the iPad 2, a kernel panic in the AES DMA early in a boot and iOS 7 and later not turning, are fixed there (2026-12-30). The machine is now a row of a table there and
here (`hw/arm/s5l8940.c`, was `n94.c`), the PMU model holds both parts (`s5l8940_pmu.c`, was `s5l8940_d1881.c`), and firmwarekit's
`n94_recipe.rs` and `n94nand.rs` are `a5_recipe.rs` and `a5nand.rs`: older notes below use the old names. 9.3.6's frame rate is good enough for
now (the user's call), so problem 3 below waits.

## Where it was left (2026-12-29, second session: the second-boot hang, and jailbreaking 8.x and 9.x)

9.3.6 starts again after its first boot, and 8.4.1 and 9.3.6 can be jailbroken: Cydia, a writable root, AFC2 and `.deb`
installs, without Substrate. The app offers it. Only firmwarekit and the app changed, not the engine, so save states still
load. A device needs preparing again to get either. Take the open problems below next.

## The session before (2026-12-29, framerate and jailbreak)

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

This session rebuilt the engine and firmwarekit and ran `build.sh install`, so a new `EngineVersion()` **breaks old save
states** (expected). Devices prepared this session: 970 (9.3.6), 850 (8.4.1); jailbroken 614 (6.1.3), 713 (7.1.2).

## What works

| iOS | Prepares | Starts | Touch | Clean shutdown | Wi-Fi | GL CoreAnimation | Jailbreak |
| --- | --- | --- | --- | --- | --- | --- | --- |
| 5.0 (9A334) | yes | home screen | yes | yes | yes | - | not tried |
| 5.1.1 (9B206) | yes | home screen | yes | yes | yes | - | not tried |
| 6.1.3 (10B329) | yes | home screen | yes | yes | yes | yes | **yes, verified** |
| 7.0 (11A465) | yes | lock screen | not checked | yes | not checked | - | not tried |
| 7.1.2 (11D257) | yes | home screen | yes | yes | yes | yes | **yes**, no Substrate |
| 8.4.1 (12H321) | yes | home screen | yes | yes | yes | **yes, 42 fps** | **yes**, no Substrate |
| 9.0 (13A344) | yes | never booted | - | - | - | - | - |
| 9.3.6 (13G37) | yes | home screen* | yes | yes | yes | yes (~12 fps) | **yes**, no Substrate |

*9.3.6's second boot used to stay at the Apple logo; devices prepared since the shared cache is signed again (below) start.
The GL column means CoreAnimation composites through the host GPU (it was software on 8.x and 9.x).

**Framerate (this session):** the deferred-scanout fix verified on 8.4.1 (3.4 -> 42 fps) and on 9.3.6 from a snapshot
(~10 -> ~12). Measure with `tools/fps.ps1` from a `home` snapshot; A/B with `LT_SCANOUT_DEFER=off`. 6.1.3 was already fast
(no GPU compositing path like 8/9's).

**Jailbreak:** 6.1.3 has everything, Substrate included (`tools/jb.py`). 7.1.2, 8.4.1 and 9.3.6 were checked for Cydia's own
setup (`dpkg -l` goes from 30 packages to 133 or so), a writable root and a `.deb` install; 8.4.1 and 9.3.6 also for Cydia
opening, and 8.4.1 for AFC2 listing `/`. Cydia's repositories weren't tried (the test runs have the internet off). Their
bootstrap has no Substrate, so tweaks don't load: a Substrate that starts at boot on 7.x and later is what's missing.
A jailbroken 9.3.6 showed its progress bar for three starts of 2 to 7 minutes before its first lock screen.
**Not checked:** installing an app on 8.x/9.x, the window (only `--run` used), devices other than the 4S/iPhone 4.

## Open problems, in the order to take them

1. **A kernel panic on 9.3.6,** once in six first boots: `vm_page_check_pageable_safe: trying to add page from compressor
   object`, 3.5 minutes in. A kernel thread touched compressor memory with no page behind it; why isn't known. iOS restarted
   and went on. Catch it with a breakpoint on `panic` (0x80020ec0), `bp.py`. (Perhaps gone: `../other-a5/README.md`, "a frame could be written over memory".)
2. **"Trust This Computer?"** comes up on every new 8.x and 9.x device, and USB services wait for the answer. A quick `--tap`
   doesn't press Trust: hold it, `--swipe 0.29,0.62,0.29,0.62,<t>,0.2` (homesnap.ps1 -Trust, jb.py and fps.ps1 do this).
3. **Finish 9.3.6's framerate** (put off, see the top; much of it was the engine's, see "Speed" in `../other-a5/README.md`, and the 4S wasn't measured again since). 8.4.1 reaches 42 fps; 9.3.6 only ~12. Its `glFlush` own-time dominates (`LT_GL_THREAD_LOG`):
   find the second compositor path. Suspects still open: iOS 9's blur, `it_typein` polling every process every 25 ms, the
   guest GL call lock (`gles_call_lock`), indexing after the first boot.
4. **9.3.6's `mediaserverd` crashes** (`launchctl list` shows `-6`), jailbroken or not, and launchd starts it again. It isn't
   the page hashes, which are right now. Start from its crash report (`crash.ps1`). 8.4.1's runs.
5. **Now and then iOS doesn't halt in the 35 s it gets** (one of about ten 9.3.6 stops, from a working lock screen with
   another device running beside it).
6. **Jailbreak:** Substrate from 7.x on, then 5.x. The other A5s are in `../other-a5/README.md`.
7. **Wrong checksums:** 5.0's catalog SHA-1 was wrong; fixed, but untested downloads could share the fault.

Apart from the 4S, an idea the user asked about: an old iPod look for the window. It needs no Qt: ImGui can draw it (a small
theme file with a glossy bar, list rows and a title bar). Not started; ask first whether the sidebar changes too.

An interrupted first boot (iOS is still behind its progress bar) brings Setup back on 7.1.2. The first boot takes about 2
minutes there, and 5 to 6 on 8.4.1 and 9.3.6.

## What was found and changed

The second session (the hang, the jailbreak):

- **The root remount check on 8.x and 9.x** is 7.x's, compiled to a short branch: `bne` over "error = EPERM, leave".
  `rootfs_patch::short_branch` finds it by its shape and makes it a `b`, one byte (0x800d9ecc on 8.4.1, 0x800f1380 on 9.3.6).
  The sandbox patch fitted as it was: 8.4.1's `sb_evaluate` has an early "allow" exit that writes the same result.
- **AFC2 on 8.x and later:** there is no `Lockdown/Services.plist`; the list is XML inside `lockdownd`. `cydia::with_service`
  adds to it in place, with the room its indentation takes. (`/Library/Lockdown/ServiceAgents` is read only on disk images.)
- **Cydia never set itself up on 8.x** because launchd no longer reads `/Library/LaunchDaemons`. The boot job
  `com.qemu.it-daemons` loads the folder, which also covers daemons that packages add.
- **`.deb` installs on 8.x and later** failed as "The guest tools aren't answering": `launchctl submit` is refused there (126,
  "Request type is no longer supported"). The worker writes a job file and uses `launchctl load`, on every version.
- **"Invalid HostID"** for good, on iOS 7 and later, once iOS didn't know the PC's pairing record: after an erase, or a save
  state from before the pairing. The app now drops the record and pairs again (`Lockdown` in `services.cpp`). Test runs from a
  snapshot cause it too, as they pair a copy of the device that is thrown away.

The first session (framerate, software-render, jailbreak):

- **Deferred scanout (`gles-host-scanout.c.inc`, new):** CoreAnimation renders into the surface the display scans out and
  `glFlush`es it many times a frame; each flush copied the whole 640x960 surface back from the GPU (half the wall time). The
  display now names the surfaces it scans (`gles_scanout_hook`, from `s5l8930_display.c`'s latch, without the BQL), a flush
  leaves those on the GPU (`gles_surface_flush` -> `scanout_defer`), and the latch that shows one waits for its copy on the GL
  thread. 8.4.1: 3.4 -> 42 fps. `LT_SCANOUT_DEFER=off` for A/B. Needs the GL thread (`LT_GL_THREAD`).
- **9.3.6 drew in software:** iOS 9's dyld obeys `enable-dylibs-to-override-cache` only for a *development* shared cache, so
  Apple's OpenGLES loaded, found no GPU, and composited on the CPU. `system_edits::take_any_cache_for_development` patches
  dyld's cache-type test (`ldrd r0,r1,[r0,#0x68]; orrs r0,r1` -> answer "development"; 3 sites on 9.x, none on 8.x) instead of
  editing the cache's own type byte, which broke every process's page hash. Replaces the earlier
  attempt that edited the cache byte and caused a worse hang.
- **`--swipe` paced at 60 moves/s** (`src/main.cpp`), with `timeBeginPeriod(1)`; it was 25/s, capping every drag at ~21 fps.
- **Snapshot GL surfaces keep their page lists** (`gles-host-snapshot.c.inc`, SNAP_VERSION 5): a restored surface was
  untracked until its next bind, so the panel's surface (bound once) was copied back at every flush through a possibly
  read-only mapping. Also `gles_surface_resolve` now retries the page map when the walk just misses a page the other core
  mapped, instead of giving the surface up for good.
- **9.3.6's second boot hung at the Apple logo** because firmwarekit edited launchd's job list in the dyld shared cache without
  signing the cache again. The list starts at +0x640 of `xpcd_cache.dylib`, in the same page as its Mach-O header, and our guest
  OpenGLES reads every image's header: SpringBoard and backboardd read a page with a wrong hash, lost `CS_VALID` and their
  entitlements with it, and SpringBoard waited forever for `tccd` to ask about a right it had. `DyldSharedCache::sign` now
  hashes the cache again, ad hoc as Apple's is. Its code directory has a scatter table, which the signer accepts when the
  hashes are in file order (`hashes_in_file_order`). Checked with `badpages.ps1`: 51 pages in 3 processes before, none after;
  and with `second.ps1`: 3 of 3 second boots reach the lock screen. Older devices keep the bug: prepare them again.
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
tools\badpages.py / badpages.ps1                       pages that cost a 9.3.6 process its CS_VALID, by process (should be none)
tools\dsccheck.py CACHE...                             the same check for a whole shared cache file, bad pages named by image
tools\second.ps1 -Device 980 -Runs 3                   second boots from the state a first boot left, woken with Home at the end
tools\cscheck.py FILE...                               are a Mach-O's own signed page hashes right? (every fat slice)
tools\symb.py cache report.ips                          an iOS crash report's threads named from the shared cache
tools\ksym.py / kdis.py kernel                          a decrypted kernel's symbols / Thumb disassembly from an address
tools\cxr.py cache image addr...                        shared-cache code that makes or calls an address (movw/movt/add pc, bl)
tools\jbfit.py kernel...                               does 7.1.2's remount pattern fit a kernel, and code shaped like it
tools\health.py 985 app28 home                          is a build all right? a screenshot and the services that matter (~40 s)
tools\a5fw.py, cmpdt.py                                 other devices' keys, catalog entries and device trees, and what differs from the 4S's
tools\touch.py 210 app33 home                          where taps land on an iPad or iPod touch 5, on a Safari page that writes them down
tools\go.py 300 app60 home 30 home@8 "pt:tap:40,414@9" shot@14 "sh:/bin/launchctl list@20" info@25
                                                      one run, its actions in a line, the JSON quoted right; -t traces, -g filters, -i internet
tools\dtedit.py KBOOT.bin 'dock:compatible=dock,9pin'  changes a prepared device's device tree, to try what iBoot does without preparing again
```

Not for comparisons: `-Prof`, `LT_GL_THREAD_LOG` and the samplers all cost speed. A/B with `LT_SCANOUT_DEFER=off`.

Test devices: 613 (6.1.3), 712/842/940 (older build), 614 (6.1.3 jailbroken), 713 (7.1.2 jailbroken), 850 (8.4.1). **Don't use 970
(9.3.6):** it's from before the second-boot fix, and its `home` snapshot shows the Apple logo. Use 985. The guest agent
doesn't answer from 713's `booted` snapshot, though it does after a real boot. `home` snapshots on 613/842/940/950/970/850 start fps.ps1 at the home screen; `booted`/`good`
are lock-screen snapshots. 936-939, 950-962 and app1-app20/res1-res20 are throwaways from this session's bisection and can go;
app28/res28 is the current build (`mkapp.ps1`). From the second session: 980 (9.3.6), 981 (8.4.1), 984 (8.4.1 jailbroken) and
985 (9.3.6 jailbroken), the last three with `home` snapshots; 982 (a clone whose `base` is a junction to 980's) and 983 can go.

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
