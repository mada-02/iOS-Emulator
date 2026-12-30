# The other A5 devices: what each one needs

The iPhone 4S works (`../iphone-4s/README.md`: read it first, its test scripts and lessons apply here too), and so does the iPad 2 Wi-Fi, on
6.1.3 to 9.3.5. This is what was learnt from it, and the plan for the rest. The facts come from Apple's own device trees (iOS 6.1.3, build
10B329, the same for every board), compared with the 4S's on 2026-12-29. What is a guess says so.

## The iPad 2 Wi-Fi on 6.1.3

Checked on `-M iPad-2` (iPad2,1, k93ap, 10B329): it prepares (about 2 minutes), reaches the lock screen in 45 s, unlocks, turns, takes taps within
2 points of their aim (`touch.py`), has the Home and volume buttons, typing, Wi-Fi (a web page in Safari), USB (`info`, files), restores
snapshots, starts again and shuts down cleanly. `health.py` shows SpringBoard, backboardd, mediaserverd and wifid running.
Jailbroken it has all the 4S has on 6.1.3: Cydia, Substrate loaded in SpringBoard, a writable root and AFC2. (Cydia's repositories weren't tried.)

**After `build.sh install`, rebuild the app too.** An exe older than the catalog used to close when a board it didn't know was picked; `Catalog()` now
leaves such boards out (`KnownBoard`), checked with a made-up board in the catalog.

## Where it was left (2026-12-30, second session)

**The iPad 2 Wi-Fi on 7.1.2, 8.4.1 and 9.3.5 (stock)** prepares without any change to firmwarekit and reaches the home screen, with SpringBoard, backboardd,
mediaserverd and wifid running (9.3.5's `mediaserverd` too, unlike the 4S's on 9.3.6). Taps on 7.1.2 are within 2 points, with 6.1.3's fit; not measured on 8.x and 9.x.
Typing works on 7.1.2, and `info` and files on 7.1.2 and 8.4.1. First boots: about 1.5 minutes on 7.1.2, 3 on 8.4.1, 5 on 9.3.5.

**The iPad2,4 (S5L8942, `k93aap`, `-M iPad-2-2012`)** is in the source of the engine, firmwarekit and app. On 6.1.3 it passes everything: home screen, services, USB, a web page,
turning, clean shutdown. 7.1.2 reaches its home screen with its services and USB. 8.4.1 and 9.3.5 prepare, but their first boots were cut up by the PC going to
sleep: 9.3.5 has its services but was still behind its progress bar on the second boot, 8.4.1's second first boot wasn't looked at.

**It isn't installed:** `resources/` has the engine and firmwarekit from before this session, so the iPad2,4's catalog entries are `coming_soon` (the app hides them). To release it: finish the panic below, `build.sh all`
(the engine in `EXTERNAL/build/dll` right now is a **debug build with random stalls, don't install it**), set the entries' status, rebuild the app. Save states will stop loading then.

**Next, in this order:**

1. **A kernel panic in the AES DMA, on every A5,** `CDMA M2M unexpected interrupt` (6.x) or `CHN1: M2M unexpected interrupt` (7.x), `CSR 0x188`, some 10 to 15 s into a boot when the PC is busy.
   It stays at the Apple logo afterwards. The released engine has it too.
   - The handler enables its channel and panics if it was off: it ran once more after the work was done.
   - 6.x, understood: the line stays up after the first report, so the AIC reports the vector again. If that core stalls before acting on the second report, a thread on the other core has
     finished and re-enabled the vector, and the stale report counts as a new one. `s5l8940_aic_report_once` reports these two vectors once until their line drops or they're unmasked.
     With stalls forced (`dbg.py`), 4 of 4 boots of 6.1.3 panicked before it and 0 of 6 after.
   - **7.1.2 still panicked with that fix,** once, with Wi-Fi traced and another device running. Its handler (k93 11D257, 0x8083da14; the 4S's kernel has other addresses) was called straight from the interrupt.
     4 boots with `dbg.py`'s stalls were clean, so the hole is somewhere it doesn't stall. Not understood yet. Try longer stalls, a stall after every AIC and DMA access, and `-trace enable=ipod_touch_sdio_log`, which slows everything.
2. **iOS 7 and later don't turn on the A5s** (iPad 2 and 4S; 6.1.3 does). iOS never reads the accelerometer: it only arms the chip's jolt interrupt (registers 0x30 to 0x33) and never asks for a
   `ReportInterval`, though Safari is open. The iPhone 4 (A4) on 7.1.2 polls it 10 times a second there (`safturn.py`), so the model is fine and the difference is in user space or the A5's device tree. Not the side switch (tried both ways).
3. **Safari on 7.1.2 loads forever** (iPad 2, Wi-Fi on SDIO), though iOS has its address and reaches the proxy, where its TLS handshakes end early. 6.1.3 loads pages. `web.py` traces it, but its only run hit the panic. Ruled out: `tlv`
   flow control (not asked for on SDIO); `bus:txglom` is about the chip's own frames. A page on 8.4.1 and 9.3.5 wasn't tried. From a snapshot, 7.x and later stay offline: use a real boot (`pad.py <device> <app> boot`).
4. The iPad2,4 on 8.4.1 and 9.3.5, and **the iPad 2 jailbroken** on 7.1.2, 8.4.1 and 9.3.5: prepared (272, 285, perhaps 294), never started. The app already offers it.
5. The iPod touch 5 and iPad mini, which also need **pictures drawn** in the style of `resources/skins/` (the rules are in CLAUDE.md,
   "Device pictures"). The iPad 2 wears `ipad.svg`; one of its own (thinner bezel edge, same screen) can wait.

Not checked on the iPad 2: sound, long sleeps, the window's landscape button (`--run`'s motion works), installing an app, and the compass, whose DT mount (`100 ff 10000`) the AK8975 model ignores.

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

Test devices, iPad2,1: 210 (6.1.3), 211 (6.1.3 jailbroken), 271 (7.1.2; its last boot was cut off by the panic), 284 (8.4.1), 293 (9.3.5). iPad2,4: 240, 247, 248, 249 (6.1.3, 7.1.2, 8.4.1, 9.3.5).
241 and 278 are clones of 240 and 271 for `race.ps1` (their `base` is a junction to it) and can go. 620 is the 4S on 6.1.3. `app34` is the released engine, `app38`/`res38` this session's last clean one, `app36` the debug one.
A `home` snapshot only loads in the app that saved it: 210, 284, 293 and 620 were saved with `app37`, 240 too, 247 with `app38`, 271 with `app34`.

## The devices

| Device | Board | Chip | Screen | iOS | Wi-Fi | PMU | Extra |
| --- | --- | --- | --- | --- | --- | --- | --- |
| iPhone 4S (done) | n94ap | S5L8940 | 640x960 | 5.0 to 9.3.6 | USB, BCM4330 | D1881 | |
| **iPad2,1** iPad 2 Wi-Fi (6.1.3 to 9.3.5) | k93ap | S5L8940 | 1024x768 | 4.3 to 9.3.5 | **SDIO** | D1946 | |
| iPad2,2 iPad 2 GSM | k94ap | S5L8940 | 1024x768 | 4.3 to 9.3.5 | SDIO | D1946 | modem, GPS |
| iPad2,3 iPad 2 CDMA | k95ap | S5L8940 | 1024x768 | 4.3 to 9.3.6 | SDIO | D1946 | modem, GPS |
| **iPad2,4** iPad 2 (2012; not installed yet) | k93aap | **S5L8942** | 1024x768 | 5.1 to 9.3.5 | SDIO | D1946 | |
| **iPod5,1** iPod touch 5 | n78ap | S5L8942 | 640x1136 | 6.0 to 9.3.5 | USB, BCM4334 | D1881 | CS42L81 audio |
| **iPad2,5** iPad mini Wi-Fi | p105ap | S5L8942 | 1024x768 | 6.0 to 9.3.5 | USB, BCM4334 | D1946 | CS42L81 audio |
| iPad2,6, iPad2,7 iPad mini | p106ap, p107ap | S5L8942 | 1024x768 | 6.0.1 to 9.3.6 | USB, BCM4334 | D1946 | modem |

The screens are the products' published ones (iBoot fills them in, so the device trees don't say), and the BCM4334 is from the
kernel's own list of modules (`N41/N78/P10x Heineken - 4334B2`). The Apple TV 3 (S5L8942 and S5L8947) is an A5 too, but has no touch screen; leave it out.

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

- **Wi-Fi:** a BCM4334 on the same USB port 3 as the 4S's chip: USB ID `0a5c:bd1a` and chip ID `0x4334` in `bcm43xx_usb.c`, which has
  the 4330's built in. The kernel takes 6.10.56.217 for its firmware's version. Ready pins: iPod 0x101 and 0x100, reset on PMU GPIO 0xa; iPad 0x603 and 0x602, reset on PMU GPIO 3. The module's
  strings pick the board in the kernel's list (`module-instance` is `beegees` on the iPod, `borg` on the iPad).
- **Audio:** a CS42L81 on **spi2** instead of a codec on I2C, and CS35L19 speaker amplifiers at i2c0 `0x40` (and `0x41` on the iPad),
  fed by two new `mca` blocks (0x34196000, 0x34197000). None is modelled. Expect `mediaserverd` to wait for them.
- **Dock:** the Lightning chip `tristar` at i2c0 `0x1a`. Not modelled; USB may depend on it to say that a cable is in.
- **Accelerometer:** an AP3DSH at `0x1d`, not the LIS331DLH. The iPad's compass is an AKM8963 at `0x0c`. Not modelled.
- **iPod:** no console UART (`uart0` is gone), so `serial.log` may stay empty: find where its kernel logs before anything else. Also no
  battery gauge on uart5, no i2c1, and a taller screen, which the skin and the touch profile need.
- **iPad mini:** the PMU's interrupt is GPIO 0x13 (0x0d elsewhere), touch's 0x16 (0x15 elsewhere), and Bluetooth is on uart1.

## What a new board takes in the code

- **Engine:** a row in `s5l8940.c` (`S5L8940Board`: ID, I2C parts, mounts, pins, touch profile, Wi-Fi chip) with its machine type, and one in `ios_devices`
  (`qemu-ios-ui.c`). An S5L8942 board needs its pins to come from the board too (`iPad-2-2012` is the example). The PMU's interrupt pin
  (`0x0d`) and Wi-Fi's ready pins are still fixed in the code: the iPad mini and iPod touch have others.
- **firmwarekit:** `kboot::Board` (screen, `board_id`, model, `chip_id`) and `for_board`, which still **falls back to the iPad 1** for a name it doesn't
  know; `is_a5` (`s5l8940x`, `s5l8942x`); `boot.rs` (`Board`); `create::board_for`; and `A5Board` (the seed's prefix, the logical page).
  Board IDs: k93 4, k94 6, k95 2, k93a 6, p105 10, p106 12, p107 14, n78 0.
- **App:** `kBoardFamilies` (`engine.cpp`), the names (`library.cpp`), the grid's order (`firmware.cpp`), the skins (`skin.cpp`).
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
a5fw.py dt 10B329 iPad2,1 iPod5,1       their device trees into a5-work\dec\<product>-<build>.dt.bin (the eight 10B329 ones are there)
cmpdt.py REFERENCE OTHER...             what differs from the 4S's tree (dec\10B329\DeviceTree.bin)
dt.py TREE [NODE]                       a whole tree, or one node, as text
touch.py 210 app37 home                 where taps land on an iPad (6.x to 9.x)
pad.py 210 app37 home|boot=70           an iPad's checks in a minute: services, USB, a web page, turning
web.py 271 app38 58                     a page in Safari from a real boot, the Wi-Fi chip traced
safturn.py 271 app38 SLIDE SAFARI 60    turns Safari and counts what the accelerometer is asked
dbg.py on|off, race.ps1                 stalls and a recorder around the AES DMA race, and boots in a loop to catch it
```
