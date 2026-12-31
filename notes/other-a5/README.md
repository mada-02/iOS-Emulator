# The other A5 devices: what each one needs

The iPhone 4S works (`../iphone-4s/README.md`: read it first, its test scripts and lessons apply here too), and so do both iPad 2 Wi-Fis (2011 and
2012), the iPod touch 5, the iPad mini Wi-Fi and the iPad 2s and iPad minis with a modem, on 6.1.3 to 9.3.x. This is what was learnt from them. The facts come from Apple's own device trees (iOS 6.1.3, build
10B329, the same for every board), compared with the 4S's on 2026-12-29. What is a guess says so.

## The iPad 2 Wi-Fi on 6.1.3

Checked on `-M iPad-2` (iPad2,1, k93ap, 10B329): it prepares (about 2 minutes), reaches the lock screen in 45 s, unlocks, turns, takes taps within
2 points of their aim (`touch.py`), has the Home and volume buttons, typing, Wi-Fi (a web page in Safari), USB (`info`, files), restores
snapshots, starts again and shuts down cleanly. `health.py` shows SpringBoard, backboardd, mediaserverd and wifid running.
Jailbroken it has all the 4S has on 6.1.3: Cydia, Substrate loaded in SpringBoard, a writable root and AFC2. (Cydia's repositories weren't tried.)

**After `build.sh install`, rebuild the app too.** An exe older than the catalog used to close when a board it didn't know was picked; `Catalog()` now
leaves such boards out (`KnownBoard`), checked with a made-up board in the catalog.

## Speed (2026-12-31, seventh session): the A5s' two cores

9.3.5 on the iPad mini felt slow. The engine was the A4's, tuned for one core, and four things didn't hold for two. Medians from snapshots of the same device (`bench.py`), the released engine (0.0.5) against this one:

| iPad mini, 9.3.5 | 0.0.5 | now |
| --- | --- | --- |
| scrolling Settings | 26 fps | 47 fps |
| turning home screen pages | 37 fps | 42 fps (17 ms a frame: the drags' turnarounds are the rest) |
| the same, in the first minutes after a boot | 34 fps | 44 fps |
| a bash loop (CPU only) | 2.1 s | 0.9 s |
| from the start to the lock screen, two side by side | 93 s | 72 s |

1. **Returns and other indirect jumps took the slow lookup** (a quarter of both cores' time): the cache of their targets (`indirect-cache`) was for one core. A block now has a slot per core (`TCGSite`, `translation-block.h`), found at `neg.site_ofs`.
   Its context numbers came from a `static` in a header, so each source file had a counter of its own and two address spaces could share a number; there is one counter now.
2. **The clock register took the global lock**, 180,000 times a second: a lock-free region smaller than a page goes through QEMU's subpage, which locks. It's the whole page now (`aic_time_read`). It cost nothing that a benchmark shows.
3. **iOS flushes a core's whole TLB each time it wakes from idle** (~250 times a second on each), because an idle A5 core leaves the cluster (ACTLR.SMP) and misses TLB broadcasts. An emulated one doesn't, so `s5l8940_tlbiall_write` skips it.
   **Alone that made things 50% slower:** tables were resized only when flushed, so those that survive stayed small and their hot pages went on evicting each other. `tlb_resize_kept_locked` gives them four slots for each page in use.
4. **Every frame copied back from the GPU walked both cores' TLBs once per run of pages**, ~40% of the GL thread, and threw the parked user TLBs away. `gles_surface_writeback` records its own write now, and a real change clears all its pages in one walk (`physical_memory_clear_dirty_pages`).

3 and 4 depend on each other: bigger TLBs without 4 halved the frame rate.

**Tested on this engine:** the mini on 9.3.5 (`pad.py`, 11 more boots), the 4S on 5.0, 6.1.3 and 8.4.1, the iPad 2 on 7.1.2, the iPhone 4 on 7.1.2 (as fast as before) and the iPod touch 2G on 4.2.1, and a snapshot saved and restored. **Older save states don't load.**

**Seen, and not explained:**
- One fresh iPhone 4 (7.1.2) stopped for good in its preparation's last boot, both CPUs idle, after `AppleKeyStore: operation failed (pid: 52 sel: 7 ret: e00002bc)`: its keybag didn't load. It never came back: 10 more on this engine and 7 on 0.0.5 were fine (`preploop.py`). Whether this engine has a part in it isn't known.
- Two boots timed with screenshots ended by themselves at about 40 s, one on each engine, with no crash record; 16 more didn't.
- One crash while the process was closing, after a clean stop (a jump to 0). Windows has records of others from earlier builds.

**Not worth chasing:** `mobileassetd` and `languageassetd` use a core for the first two minutes of every boot, but drags are as fast then as later. The still home screen redraws 10 times a second for the Clock icon's hand. "Storage Almost Full" is the small
system volume (118 MB free once jailbroken), not the data volume.

**Tools** (in `../iphone-4s/tools`): `bench.py` (A/B between builds, runs alternating: single runs differ by 30%), `hostprof.py` (where the engine's threads and the guest's kernel spend their time; its header says how), `IT_VCPU_ACCT=2` in the environment (lookups, TLB fills
and lock waits in the worker log), `boottime.py` (boots timed by their pictures), `hangs.py` and `preploop.py` (how often a boot or a fresh device's first boot hangs, two builds side by side).

## Where it was left (2026-12-31, fifth and sixth sessions): the modem models, released

**All four modem models work on stock iOS** (iPad2,2 k94ap, iPad2,3 k95ap, iPad2,6 p106ap, iPad2,7 p107ap), on 6.1.3, 7.1.2, 8.4.1 and their last 9.3.x. Each prepares, unlocks, takes touch,
opens a web page over Wi-Fi, turns, answers USB (`info`, files), runs its services, shuts down cleanly and starts again. A silent modem is enough: iOS says "Searching..." and reports `BBNotReady`.
**Jailbroken**, on 6.1.3 and their last 9.3.x, all four have Cydia, a writable root volume and AFC2, and Substrate on 6.1.3 (Cydia itself wasn't opened, and no `.deb` or app installed; 7.1.2 and 8.4.1 weren't tried jailbroken).
They are released (`experimental`), with a new engine: **older save states don't load.**

**What was done:**
- **Engine:** a row and a machine type per board (`-M iPad-2-GSM`, `iPad-2-CDMA`, `iPad-mini-GSM`, `iPad-mini-CDMA`). The siblings' shared parts are macros now (`IPAD2_PARTS`, `IPAD_MINI_PARTS`). `modem_ready` is the
  pin of a modem on the USB host that must rest low (it was the 4S's 0x201 on every board), `silent_uarts` the UARTs with nothing on them (modem, GPS, debug).
- **Product IDs** from each board's iBoot (`a5fw.py iboot`, new), and they stand next to the iPad mini's in 8.4.1's shared cache.
- **firmwarekit, the app, the catalog:** the boards everywhere "What a new board takes in the code" lists. iPad2,2 and 2,3 have the older FTL (8 KiB pages), as the iPad2,1.
- **`pad.py`** types later: on a busy new device Safari selects its address late, and text typed before that was lost.

**A kernel panic found on the way, in released code too:** `CDMA 23 should be stopped: 00000018`, once, on iPad2,7 with 9.3.6. Channel 23 is `mca0`, the speaker of the iPod touch 5 and every iPad mini. If one core halts the
channel just as the other takes its interrupt, iOS 7 and later insist that the channel reads "stopped" (state 2 in bits 16-17). A reset left 0 in the model, which on the chip means "never reset" (iOS 5's
start code says so). `ST_STOPPED` in `s5l8930_cdma.c` fixes it, on the A5s only. It comes from reading the drivers: the panic wasn't provoked on purpose, but 4 boots of 9.3.x on iPad minis since (2,7 twice, 2,6, 2,5) had none.

**The first starts of 9.3.x are slow, and that isn't a hang.** Jailbroken, both minis still showed the progress bar 5 minutes into their first boot. The guest tools answer once, early, then "aren't answering yet" until the
home screen is there. A boot that is ended during the progress bar does that work again the next time: iPad2,6 needed three. From then on all four are at the home screen within 220 s. The stock iPad2,6 that once came up very late, without a panic, fits this.
Until `com.saurik.Cydia.Startup` is done (`launchctl list` shows it without a PID), USB can answer "MUX error" or "Saving pair record failed", and `dpkg` lists too few packages.

**What the released engine was tested with** (`app70`/`res70`, the same files): all four modem models jailbroken (above) and stock on 9.3.6 (iPad2,6 and 2,7), the Wi-Fi mini on 7.1.2, 8.4.1 and 9.3.5, 6.1.3 on iPad2,1 and the
iPod touch 5, and the 4S on 5.1.1, 6.1.3 and 9.3.6. The other stock combinations ran on `app69`, the same engine without `ST_STOPPED`. The iPad 1 on 4.2.1 and the iPhone 4 on 7.1.2 start and shut down too. One of the 4S's three 9.3.6 runs didn't halt in time: its guest tools had stopped answering, without a panic, while the PC was also building the app. The same run again was fine.

**Small things, none of them the modem's:**
- `device.lock.json` records a UDID that iOS doesn't report: the A5s hash the chip's ID in (serial + ECID in decimal + Wi-Fi MAC + Bluetooth MAC). Nothing uses the recorded one.
- iOS 9 asks "Trust This Computer?" at boots after the first too, though the pairing is kept. It covers the home screen during `pad.py`. The first contact can fail with "SSL error"; the Wi-Fi mini does the same.
- `CommCenter` takes 20 s to be killed at shutdown, as on the 4S. On the iPad2,2 `locationd` looks for the modem every 2 s (`/dev/dlci.spi-baseband.cl1`).
- Safari's first opening on 8.4.1 and 9.3.x shows its bookmarks and misses the test's tap: run `pad.py` a second time.

**Testing on this PC:** memory decides. An emulator takes 1.8 GB, and with Chrome and Visual Studio open a second one left 1.5 to 2.7 GB; a preparation beside a 9.3.6 device left 0.9 GB, and Claude Code killed a
background run for it. `a5-work\lanes.ps1 -LaneA "pad:333:125,pad:323:125" -LaneB "first:353:300" -Picture NAME` runs two lanes and starts a device only when 3.6 GB are free (`pad`, `first`, `prep` and `jb` steps; the app and
resources it uses are named in `lane.ps1`). A first boot of 9.3.6 alone needs 300 s.

Test devices of these sessions: 320, 330, 340, 350 (6.1.3), 323, 333, 343, 353 (the last 9.3.x), jailbroken 325, 335, 345, 355 (6.1.3) and 329, 339, 349, 359 (the last 9.3.x). 320's and 340's `home` snapshots have a stale page in Safari. The 7.1.2 and 8.4.1 ones were deleted
for room after passing; all 16 firmwares are in `ipsw\`. 21 GB are free: a prepared device takes about 4.5 GB.

## Where the fourth session left it (2026-12-30)

**The iPod touch 5 (iPod5,1) and iPad mini Wi-Fi (iPad2,5) are released** (`experimental`), with pictures of their own. On 6.1.3, 7.1.2, 8.4.1 and 9.3.5 both prepare, reach the
home screen, take touch, open a web page over Wi-Fi, turn, answer USB (`info`, files), run their services and shut down cleanly.
Jailbroken, both have Cydia, a writable root volume and AFC2 on all four versions, and Substrate on 6.1.3 (Cydia itself wasn't opened, and no `.deb` or app installed). The 4S (5.0 to 9.3.6), both iPad 2s,
the iPhone 4 on 7.1.2 and the iPad 1 on 4.2.1 were run again on the same engine. It is a new one, so **older save states don't load.**

Three things found on the way were not the new boards' own, and are fixed for every device:

1. **USB died on 8.x and later when the PC was busy** ("Mux error", the device reconnects as ID 2). iOS turns the USB host's schedule off and waits only briefly for the status
   to follow; the EHCI model answered from the main loop, too late. iOS called it a hardware failure (`USBCMD and USBSTS did not synchronize`) and reset all of USB, the cable's
   side with it. The register write does the work itself now (`hcd-ehci.c`).
2. **A frame could be written over memory that iOS had given away.** The mini on 9.3.5 panicked once in `pmap_enter`: a page table held pixels (0xff1d5..., the wallpaper's blue).
   A rendered surface goes back to the RAM pages found at its bind, and the panel's own waits for the display to show it, which with the display off can be long after iOS freed
   it. Pages written by somebody else since are now left alone (`gles_surface_page_lost`, `gles-host.c`; `surface:writeback-lost` in the worker log when it happens). It fits the
   panic and closes a real hole, but the panic never came back to prove it: not in the runs before the fix, not since. The 4S's rare 9.3.6 panic may be the same.
3. **The test runs were ruined when the PC fell asleep** in the middle. `go.py` and `pad.py` keep it awake while they run.

**Open, none of them new-board work:**
- Once in about a dozen boots 9.3.5 on the mini never opened USB: iOS waits for all of its USB functions to register, and `Valeria` (screen capture) didn't
  (`grep "function Valeria" serial.log`). Starting it again helps. `mediaserverd`, which crashes on 9.3.x (`-6`, see the 4S's notes), is the suspect.
- 7.1.2's Wi-Fi drops one early scan after 20 s (`BCMWLAN Scan Timeout`), on the 4S too. The network stays connected.
- Not checked: sound beyond the lock and unlock clicks (recorded on 6.1.3 on both), installing an app, long sleeps.

The modem models came next: see above.

## Where the iPad 2 was left (2026-12-30, third session)

**Both iPad 2 Wi-Fis (iPad2,1 and the 2012 iPad2,4) pass on 6.1.3, 7.1.2, 8.4.1 and 9.3.5:** home screen, touch, a web page in Safari, turning, USB (`info`, files), the
services, a clean shutdown (`pad.py`, from real boots; the iPad2,4's web page on 6.1.3 was last loaded in the second session). The iPad 2 jailbroken
starts on 7.1.2, 8.4.1 and 9.3.5, with AFC2 listing the root (Cydia and a writable root checked on 8.4.1; Cydia not opened). The iPad2,4 is released: its catalog entries are `experimental`.

The three open problems of the second session were one missing piece of the model each:

1. **The kernel panic in the AES DMA:** the A5's interrupt controller **masks a vector as IACK reports it**, and the kext unmasks it after the handler. The model didn't, on a wrong
   note about the kext, and made up for it twice (`claimed`, `report_once`). Both are gone. With `dbg.py`'s stalls, 8 of 8 boots are clean (4 of 6.1.3, 4 of 7.1.2).
2. **iOS 7 and later didn't turn:** the device tree's `/product product-id` was zero, so CoreMotion found no gyro and never looked at the accelerometer. The engine fills it in now
   (`product_id` in `s5l8940.c`), so devices prepared before get it too. It's in the board's own iBoot; the ids of all devices also stand in 8.4.1's shared cache, 36 bytes apart
   around file offset 0xf3f7790, and the one that is in a board's iBoot is that board's.
   **With the id alone iOS crawled** (no unlocking on 8.4.1, no shutdown in time): it starts the gyro, whose two interrupt pins weren't wired (`gyro_int`). A new board needs both.
3. **Safari on 7.1.2 loaded forever:** 7.x's Wi-Fi driver puts several frames in one SDIO write, behind a list for the IOP (`44 55 55 44`), and the model took the list for a frame
   and lost them all. `sdio_send_batch` (`s5l8930_sdio.c`) does what the IOP's firmware does. That firmware is inside the kernelcache (`IOP_s5l8940xiop_firmware`): read it there.
   Now and then it still stopped (`Pending queue stall`, `Tx: seq 103, credit 103` in `serial.log`): a frame waiting for iOS carried the sending credit of when it was queued, too old
   after a burst. `sdpcm_credit` (`ipod_touch_sdio.c`) goes in as iOS collects the frame. 4 of 4 runs of 7.1.2 load the page since.

The iPad 2 wears `ipad.svg`; one of its own (thinner bezel edge, same screen) can wait.

Not checked on the iPad 2: sound, long sleeps, the window's landscape button (`--run`'s motion works) and installing an app.

What cost time: **press Home before a test swipe.** The display sleeps 30 s after a boot, and a swipe on a sleeping device looks like broken touch. And a slide on an unlocked
home screen holds an icon, until they all shake and no tap opens anything.

## What the iPod touch 5 and iPad mini taught

Both came up with the S5L8942 of the 2012 iPad 2, so what was missing was all board parts. In the order they stopped a boot:

- **Pins that rest low.** The GPIO model held the first iPad's board straps low on every board. 0x607, one of them, is the mini's i2c1 clock: a kernel panic,
  "SCL is stuck low". Now only the A4 boards have them (`straps`).
- **The codec, a CS42L81 on spi2** (`ipod_touch_cs42l58.c`). With nothing on the bus the first transfer never ended, `mediaserverd` hung and SpringBoard with it, at the
  Apple logo. It checks the id (42 a8 1x), and so does the driver of the speaker's amplifier, the CS35L19 on i2c0 (35 a1 9x).
- **The Lightning connector's TriStar** (`s5l8940_tristar.c`). The mini's dock is made by its driver, and USB, the charger, Wi-Fi's USB port and the codec all wait for
  the dock. The iPod's device tree has the chip too, but tells iOS to ignore it: its iBoot rewrites the dock's nodes before the kernel starts, and without
  that 8.x and 9.x panic (`fill_lightning_dock`, `kboot.rs`). The driver wants the system's id (a panic without), and an answer to each command it sends
  the cable, or it asks again 7 times a second for good. **8.x and later ask more** (0x70 to 0x84, listed in the file's top comment): the power handshake checks that the cable's voltage goes
  away when told to, at the TriStar on the mini and at the PMU on the iPod, and the id isn't complete until the cable has taken iOS's version (0x84).
  `IOAccessoryDock9Pin` in `serial.log` says what it still waits for, with a state number; the kext's table of states leads to the command.
- **Every interrupt pin of a part has to be wired, also of what isn't modelled.** The AP3DSH accelerometer's second one, left alone, rested high, which is "asserted":
  260 interrupts a second, each with I2C reads, and iOS ran so slowly that it looked hung. It's the gyro's story of the iPad 2 again. How it was found: the
  `s5l8940_aic_read` and `i2c_event` traces, counted by vector and by address (`go.py ... -t`). A healthy idle device has a few I2C transfers a second.
- **The speaker is behind an MCA port,** not i2s0: one slot (mono) on the iPod, two on the mini (`mca` in `s5l8930_i2s.c`).
- **The BCM4334** is the 4330 with another USB id and chip id, and its OTP's bounds at 0x838 and 0x83a. The module is `s=B3`, `M=HEIN V=m`: 7.x dropped the firmware for `B2`, and with it there was no Wi-Fi.
- **Touch** is a new sensor (C1F58 and C1F14) under the 4S's driver: only its family and firmware version, from the system volume's
  `usr/share/firmware/multitouch/<board>.mtprops`.
- **The iPod's kernel logs on uart1** (the device tree's `boot-console` says which). It has no gas gauge: the level comes from the PMU.

## What the iPad 2 taught

- **Its FTL is another one.** Apple's DT has `ppn-ftl-ver` 1 on the iPad2,1 to 2,3 and 2 on every other A5, so firmwarekit no longer writes it. 1 is
  ApplePPNFTL (VFL and yaFTL), whose **logical page is the whole 8 KiB page** (it asserts `lbas_per_page == 1`), so the disk has 8 KiB sectors, as the
  8 KiB allocation blocks of Apple's own system volume say. With 4 KiB ones its context pages lost their second half:
  `[PPNVFL:ERR] validate_mapping[1006] = 0`, then `WMR_Initial_Format failed 0x40000006`. `Geometry::logical_page` now carries it to the store,
  the markers, the install table (`ITINST03` has the block size), the seed volume (`Editor::format_blocks`: no allocation block or B-tree
  node smaller than a sector) and `newfs_hfs`. The FMI's AES takes any unit that divides a page
  (which one the kernel asks for here wasn't looked at; files read back right after a restart).
- **The D1946** is a D1881 with 9 event registers in place of 7 and everything after them moved, a page register (0x1e), its GPIOs' input
  levels at 0x0c, and its restart at 0x80: `s5l8940_pmu.c` has both layouts. GPIO 0xe is the cover's magnet: high is open.
- **The SDIO messages are the A4's**, byte for byte, so `s5l8930_sdio.c` serves both. The chip is a BCM4329 C0, "K94 Second" (`s=C0`, `P=K94`).
- **A lost interrupt only two cores can lose:** one core cleared the dongle's IntStatus while the other's command queued the reply, so nobody read
  it and the command timed out seconds later. The bit now stays while a frame waits (`backplane_store`, `ipod_touch_sdio.c`).
- **The accelerometer** has to be told "upright" again once its mount is known, or the UI starts sideways.
- Filter a boot log for `PPNVFL` as well as `NAND`: the FTL's errors don't all say NAND. `xr.py` is quick now.

Test devices, iPad2,1: 210 (6.1.3), 211 (6.1.3 jailbroken), 271 (7.1.2), 272 (7.1.2 jailbroken), 284 (8.4.1), 285 (8.4.1 jailbroken), 293 (9.3.5), 294 (9.3.5 jailbroken). iPad2,4: 240, 247, 248, 249 (6.1.3, 7.1.2, 8.4.1, 9.3.5).
241, 278 and 286 are clones of 240, 271 and 284 for side-by-side runs (their `base` is a junction to it) and can go. 620 is the 4S on 6.1.3. `app40` is the engine with `dbg.py`'s stalls.
iPod5,1: 300 to 303 (6.1.3, 7.1.2, 8.4.1, 9.3.5), jailbroken 305, 307, 308, 309. iPad2,5: 310 to 313, jailbroken 315, 317, 318, 319. 148 is the iPad 1 on 4.2.1, for the oldest way iOS maps surfaces.
`app70`/`res70` is the released engine. A snapshot only loads in the app that saved it; `go.py`'s `save:NAME` makes one, and `pad.py DEVICE app68 boot=92` needs none.

## The devices

| Device | Board | Chip | Screen | iOS | Wi-Fi | PMU | Extra |
| --- | --- | --- | --- | --- | --- | --- | --- |
| iPhone 4S (done) | n94ap | S5L8940 | 640x960 | 5.0 to 9.3.6 | USB, BCM4330 | D1881 | |
| **iPad2,1** iPad 2 Wi-Fi (6.1.3 to 9.3.5) | k93ap | S5L8940 | 1024x768 | 4.3 to 9.3.5 | **SDIO** | D1946 | |
| iPad2,2 iPad 2 GSM (6.1.3 to 9.3.x) | k94ap | S5L8940 | 1024x768 | 4.3 to 9.3.5 | SDIO | D1946 | modem, GPS |
| iPad2,3 iPad 2 CDMA (6.1.3 to 9.3.x) | k95ap | S5L8940 | 1024x768 | 4.3 to 9.3.6 | SDIO | D1946 | modem, GPS |
| **iPad2,4** iPad 2 (2012; 6.1.3 to 9.3.5) | k93aap | **S5L8942** | 1024x768 | 5.1 to 9.3.5 | SDIO | D1946 | |
| **iPod5,1** iPod touch 5 (6.1.3 to 9.3.5) | n78ap | S5L8942 | 640x1136 | 6.0 to 9.3.5 | USB, BCM4334 | D1881 | CS42L81 audio |
| **iPad2,5** iPad mini Wi-Fi (6.1.3 to 9.3.5) | p105ap | S5L8942 | 1024x768 | 6.0 to 9.3.5 | USB, BCM4334 | D1946 | CS42L81 audio |
| iPad2,6, iPad2,7 iPad mini (6.1.3 to 9.3.x) | p106ap, p107ap | S5L8942 | 1024x768 | 6.0.1 to 9.3.6 | USB, BCM4334 | D1946 | modem |

The screens are the products' published ones (iBoot fills them in, so the device trees don't say), and the BCM4334 is from the
kernel's own list of modules (`N41/N78/P10x Heineken`). The Apple TV 3 (S5L8942 and S5L8947) is an A5 too, but has no touch screen; leave it out.

The Apple Wiki has the keys for every public release from 5.0 on, for all eight (`a5fw.py keys`). Of the iPad 2's 4.3.x, only
4.3 has a ramdisk key, and preparing needs the ramdisk: leave 4.3.x for last.

## The order to take them

1. **iPad2,1.** The 4S's exact chip, so only board parts change. No modem. 6.1.3 is done.
2. **iPad2,4.** The iPad2,1 with the S5L8942: it shows what the newer chip changes, and nothing else.
3. **iPod5,1**, then **iPad2,5.** The S5L8942 is known by then; what is left is the BCM4334 and the audio parts.
4. The modem models, which should be their Wi-Fi siblings with the modem's nodes left unanswered, as on the 4S.

For each: 6.1.3 first (the 4S's best version, Substrate included), then 7.1.2, 8.4.1 and 9.3.5. Those bring firmwarekit's changes
for 7 to 9, which find their places by shape and may simply fit; `jbfit.py` and `cscheck.py` check them without a boot.

## What each step takes

**The same everywhere** (nothing to do): the AIC, IOP, NAND controller, display pipe, DSI, UART, I2C, USB and watchdog addresses
and interrupts, the battery gauge (bq27540 on uart5; the iPod has none), and Home and power on GPIO 0 and 1.

### 1. iPad2,1 (k93ap)

Done for 6.1.3: see "What the iPad 2 taught". Left out: the proximity chip (ad7147, i2c1 `0x2c`), which stays silent without harm. The GSM and
CDMA ones (k94ap, k95ap) should be this board with another ID and a modem that doesn't answer.

### 2. iPad2,4 (k93aap): the S5L8942

Written, see the top. What it came to: other pins (the digitizer's 0x83 is port 16, pin 3: `0x1003` in the table), the compass on i2c2, board ID 6, a second page of the AE2's registers, and the chip's name. The DMA model
goes by registers, not channel numbers, so the renumbered channels needed nothing. Its FTL is the 4S's (4 KiB sectors). The facts it was made from:

- The DMA controller has **fewer channels, and the display's are numbered differently** (0x29, not 0x2b), so take the list
  from the device tree. `ae2-version` is 2, with a larger fourth register window; the I2S switch is `i2s-switch,s5l8942x`.
- Touch interrupts on 0x83, volume is back on 2 and 3, i2c1 is gone and the compass is on i2c2.
- The USB host has no second register window (`0x36700000` on the 4S, where the engine leaves it unmodelled anyway).
- firmwarekit's `is_a5` only knows `s5l8940x`. The new chip needs its own name and ID (`s5l8942x`, `0x8942`), as iBoot fills them in.

### 3. iPod5,1 (n78ap) and iPad2,5 (p105ap)

Done: see "What the iPod touch 5 and iPad mini taught".

### 4. The modem models (k94ap, k95ap, p106ap, p107ap)

**Done: see the top.** The plan it was made from follows; its guesses held. Each is its Wi-Fi sibling with another board ID, product ID and a modem that doesn't answer. What their 6.1.3 trees have and the sibling's lacks
(`cmpdt.py`, 2026-12-31; everything else that differs is only a renumbered GPIO phandle):

| Device | Sibling | Board ID | Modem | Also new |
| --- | --- | --- | --- | --- |
| iPad2,2 (k94ap) | iPad2,1 | 6 | `baseband,k94` on spi2 (interrupt 0xb) and uart2 | uart1 (debug), GPS BCM4750 on uart4 (interrupt 0x17) |
| iPad2,3 (k95ap) | iPad2,1 | 2 | `baseband,n90` on spi2 (0xb) and uart2: the iPhone 4's kind | the same |
| iPad2,6 (p106ap) | iPad2,5 | 12 | `baseband,n41` on the USB host, `usb-ehci/hsic-baseband` (0x18, 0xd) | uart4 (debug) |
| iPad2,7 (p107ap) | iPad2,6 | 14 | the same | nothing: the two trees list the same parts |

No new chip has to be modelled if the silent modem works, and no picture drawn (`ipad.svg`, `ipad-mini.svg`). k94ap's board ID is k93aap's too, but the chip differs (S5L8940).

**What is known to help:** the 4S has a modem and runs with it silent. Its node stays matched (`kboot.rs`, the comment at `n94`), the HSIC radios' DEVICE_READY inputs rest low (`s5l8940.c`), and iOS says
"Searching..." or "No Service". `kboot.rs` fills in the baseband's identity (`device-imei`, `snum`), and unmatches the node on boards without `radio`. That is the way out if a modem's driver hangs a boot:
the device is then its Wi-Fi sibling in all but name.

**Guesses, to check first:** that a silent modem on spi2 (iPad 2) is as harmless as the 4S's on USB; that CommCenter gives up instead of restarting for good; that the GPS on uart4 may stay silent. A bus with nothing on it can hang
a driver, as the mini's spi2 did, so if a boot stops at the logo look there.

**The order:**
1. iPad2,6, the likeliest to just work (the mini's board, the 4S's kind of modem), then iPad2,7, which should need only its IDs. Then iPad2,2, then iPad2,3.
2. For each: the IDs (the product ID as under "Where the iPad 2 was left", 2), the rows listed in "What a new board takes in the code", then the catalog entries as `coming_soon`.
3. 6.1.3 first. When it reaches the home screen, prepare 7.1.2, 8.4.1 and the last 9.3.x (iPad2,3, 2,6 and 2,7 go to 9.3.6), two at a time.
4. The checks under "How to know a step is done", with `pad.py`, two devices at a time; then one jailbroken preparation of 6.1.3 and of 9.3.x per board.
5. The 4S and one iPad 2 and iPad mini again, `coming_soon` to `experimental`, `build.sh install`, the app, README.md and CLAUDE.md, commit.

**The disk:** 16 firmwares are about 20 GB and a prepared device about 4.5 GB, so all of them side by side want some 90 GB, of the 108 GB free on 2026-12-31. Test devices of finished boards
(`a5-work/data/library/records`) and their `prep/` folders can make room: ask the user before deleting them.

## What a new board takes in the code

- **Engine:** a row in `s5l8940.c` (`S5L8940Board`: ID, product ID, I2C parts, mounts, every part's pins, touch profile, Wi-Fi chip) with its machine type, and one in `ios_devices`
  (`qemu-ios-ui.c`).
- **firmwarekit:** `kboot::Board` (screen, `board_id`, model, `chip_id`) and `for_board`, which still **falls back to the iPad 1** for a name it doesn't
  know; `is_a5` (`s5l8940x`, `s5l8942x`); `boot.rs` (`Board`); `create::board_for`; and `A5Board` (the seed's prefix, the logical page).
  Board IDs: k93 4, k94 6, k95 2, k93a 6, p105 10, p106 12, p107 14, n78 0.
- **App:** `kBoardFamilies` (`engine.cpp`), the names (`library.cpp`), the grid's order (`firmware.cpp`), the skins (`skin.cpp`, drawn from the device's published size).
- **Catalog:** `a5fw.py entry PRODUCT BUILD...` prints the entries, `status: untested` until each has started once.
- A new engine means a new `EngineVersion()`: existing save states stop loading, so gather engine changes into few releases.

## How to know a step is done

As on the 4S, for each board and version: it prepares, reaches the home screen, takes touch where the finger is, turns, shuts
down cleanly, starts a second time (`second.ps1`), has Wi-Fi, and `health.py` shows SpringBoard, backboardd, mediaserverd and wifid
running. Then the 4S again, since the code is shared.

## Tools for this (in `../iphone-4s/tools`)

```
a5fw.py keys iPad2,1                    which versions have every key
a5fw.py entry iPad2,1 11D257            a catalog entry, from api.ipsw.me and The Apple Wiki
a5fw.py iboot 10B329 iPad2,6            its iBoot, decrypted, which holds the board's product ID
a5fw.py dt 10B329 iPad2,1 iPod5,1       their device trees into a5-work\dec\<product>-<build>.dt.bin (the eight 10B329 ones are there)
cmpdt.py REFERENCE OTHER...             what differs from the 4S's tree (dec\10B329\DeviceTree.bin)
dt.py TREE [NODE]                       a whole tree, or one node, as text
touch.py 210 app37 home                 where taps land on an iPad (6.x to 9.x)
pad.py 210 app37 home|boot=70           an iPad's checks in a minute: services, USB, a web page, turning
web.py 271 app38 58                     a page in Safari from a real boot, the Wi-Fi chip traced
safturn.py 271 app38 SLIDE SAFARI 60    turns Safari and counts what the accelerometer is asked
dbg.py on|off, race.ps1                 stalls and a recorder around the AES DMA race, and boots in a loop to catch it
go.py 300 app57 home 30 ACTION@TIME...  one run with taps, shell commands, traces and shots in a line: start here
```
