# The other A5 devices: what each one needs

The iPhone 4S works (`../iphone-4s/README.md`: read it first, its test scripts and lessons apply here too), and so does the iPad 2 Wi-Fi on
6.1.3. This is what was learnt from it, and the plan for the rest. The facts come from Apple's own device trees (iOS 6.1.3, build
10B329, the same for every board), compared with the 4S's on 2026-12-29. What is a guess says so.

## Where it stands (2026-12-30): the iPad 2 Wi-Fi on 6.1.3

Checked on `-M iPad-2` (iPad2,1, k93ap, 10B329): it prepares (about 2 minutes), reaches the lock screen in 45 s, unlocks, turns, takes taps within
2 points of their aim (`touch.py`), has the Home and volume buttons, typing, Wi-Fi (a web page in Safari), USB (`info`, files), restores
snapshots, starts again and shuts down cleanly. `health.py` shows SpringBoard, backboardd, mediaserverd and wifid running.
Jailbroken it has all the 4S has on 6.1.3: Cydia, Substrate loaded in SpringBoard, a writable root and AFC2. (Cydia's repositories weren't tried.)

**The crash seen with it (2026-12-30, solved):** clicking the iPad 2 in Add Device closed the app at once (`0xc0000409` in Windows' Application log, nothing
in `app.log`). The exe in `build\Release` was older than the catalog: `build.sh install` puts new resources beside a built exe, and the version page
asked the old one's `NeedsBootrom` about a board it didn't know, which throws inside the window's frame. Rebuilding the app is the cure, so
**after `build.sh install`, rebuild Release too.** To check: `IOS_EMULATOR_UI_PAGE=add` with `IOS_EMULATOR_UI_PRODUCT=iPad2,1` and a `UI_SHOT` exits 0.
Still open: a board the app doesn't know should be left out of the grid (`Catalog()` in `firmware.cpp`) instead of ending the app. No crash of the
iPad 2 itself, or of its worker, has been seen.

**Next, in this order:**

0. The small fix just above.

1. **The iPad 2's other versions:** 7.1.2, 8.4.1 and 9.3.5. `a5fw.py entry iPad2,1 <build>...` writes their catalog entries. Look out for what depends
   on the 8 KiB sectors (below), and measure the taps again: the frame was fitted on 6.1.3 only.
2. **iPad2,4,** the S5L8942 (below).
3. The iPod touch 5 and iPad mini, which also need **pictures drawn** in the style of `resources/skins/` (the rules are in CLAUDE.md,
   "Device pictures"). The iPad 2 wears `ipad.svg`; one of its own (thinner bezel edge, same screen) can wait.

9.3.6's frame rate on the 4S is good enough for now (the user's call). Its known fault: 9.3.6's `mediaserverd` keeps crashing.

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

Test devices: 210 (iPad 2, 6.1.3, with a `home` snapshot for `app33`), 211 (the same, jailbroken), 620 (4S, 6.1.3, prepared with today's
firmwarekit). `app33`/`res33` is the current build; `app30` to `app32` can go.

## The devices

| Device | Board | Chip | Screen | iOS | Wi-Fi | PMU | Extra |
| --- | --- | --- | --- | --- | --- | --- | --- |
| iPhone 4S (done) | n94ap | S5L8940 | 640x960 | 5.0 to 9.3.6 | USB, BCM4330 | D1881 | |
| **iPad2,1** iPad 2 Wi-Fi (6.1.3 done) | k93ap | S5L8940 | 1024x768 | 4.3 to 9.3.5 | **SDIO** | D1946 | |
| iPad2,2 iPad 2 GSM | k94ap | S5L8940 | 1024x768 | 4.3 to 9.3.5 | SDIO | D1946 | modem, GPS |
| iPad2,3 iPad 2 CDMA | k95ap | S5L8940 | 1024x768 | 4.3 to 9.3.6 | SDIO | D1946 | modem, GPS |
| **iPad2,4** iPad 2 (2012) | k93aap | **S5L8942** | 1024x768 | 5.1 to 9.3.5 | SDIO | D1946 | |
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
  (`qemu-ios-ui.c`). An S5L8942 board needs its interrupts, DMA channels and AE2 windows to come from the board too. The PMU's interrupt pin
  (`0x0d`), the digitizer's (`0x15`) and Wi-Fi's ready pins are still fixed in the code: the iPad mini and iPod touch have others.
- **firmwarekit:** `kboot::Board` (screen, `board_id`, model, `chip_id`) and `for_board`, which still **falls back to the iPad 1** for a name it doesn't
  know; `is_a5`, which only knows `s5l8940x`; `boot.rs` (`Board`); `create::board_for`; and `A5Board` (the seed's prefix, the logical page).
  Board IDs: k93 4, k94 6, k95 2, k93a 6, p105 10, p106 12, p107 14, n78 0.
- **App:** `BoardFamily` and `Experimental` (`engine.cpp`), the names (`library.cpp`), the grid's order (`firmware.cpp`), the skins (`skin.cpp`).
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
touch.py 210 app33 home                 where taps land on an iPad
```
