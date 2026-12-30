# The other A5 devices: what each one needs

The iPhone 4S works (`../iphone-4s/README.md`: read it first, its test scripts and lessons apply here too). This is the plan for
the rest. Nothing below is built yet. The facts come from Apple's own device trees (iOS 6.1.3, build 10B329, the same for every
board), compared with the 4S's on 2026-12-29. What is a guess says so.

## Start here (decided with the user, 2026-12-30)

- **Take the iPad 2 Wi-Fi (iPad2,1, k93ap) on iOS 6.1.3 (10B329) next.** Not started: no code has changed yet.
- **Draw the iPod touch 5 and iPad mini** in the style of the pictures in `resources/skins/` (the rules for them are in CLAUDE.md, "Device
  pictures"). They can wait for those devices; the iPad 2 starts on `ipad.svg`.
- 9.3.6's frame rate on the 4S is good enough for now. Don't go back to it.

First steps, each one checked before the next:

1. **Get the firmware and its kernel.** Add `k93ap-10B329` to `resources/firmware-catalog.json`, shaped as `n94ap-10B329`: the address, size and
   SHA-1 from api.ipsw.me, the keys from The Apple Wiki (page `Keys:BrightonMaps 10B329 (iPad2,1)`; `key_pages` in `a5fw.py` reads it).
   Then `get-ipsw.ps1`, and decrypt it into `a5-work\dec\` under a name of its own: `dec\10B329` is the 4S's.
2. **Read the kernel** for the three unknowns: `AppleD1946PMU`'s registers, the Wi-Fi module's string, and the A5's SDIO commands
   (`kern.py`, `kfn.py`, `strs.py`).
3. **Engine:** turn `n94.c` into a table of boards with the 4S as its only row, then check the 4S still works (`health.py 614 app<n> booted`,
   and a real boot). A new engine refuses old snapshots, so make new ones (`homesnap.ps1`).
4. **Add the iPad's row** and the D1946, then firmwarekit's `kboot::Board` and recipe, and boot the install ramdisk until `it_install: done`.
5. **Start iOS** to the lock screen, then touch, buttons and rotation, and Wi-Fi last: nothing else waits for it.
6. **The app** (grid, name, picture, "Experimental"), a second boot, a clean shutdown, Wi-Fi, and the 4S again.

The 4S was all right on 2026-12-29 (6.1.3, 7.1.2, 8.4.1 and 9.3.6, engine and firmwarekit as committed; test app `app28`), so anything that
breaks there from now on is new. Its known fault: 9.3.6's `mediaserverd` keeps crashing.
## The devices

| Device | Board | Chip | Screen | iOS | Wi-Fi | PMU | Extra |
| --- | --- | --- | --- | --- | --- | --- | --- |
| iPhone 4S (done) | n94ap | S5L8940 | 640x960 | 5.0 to 9.3.6 | USB, BCM4330 | D1881 | |
| **iPad2,1** iPad 2 Wi-Fi | k93ap | S5L8940 | 1024x768 | 4.3 to 9.3.5 | **SDIO** | D1946 | |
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

1. **iPad2,1, on 6.1.3.** The 4S's exact chip, so only board parts change. No modem.
2. **iPad2,4.** The iPad2,1 with the S5L8942: it shows what the newer chip changes, and nothing else.
3. **iPod5,1**, then **iPad2,5.** The S5L8942 is known by then; what is left is the BCM4334 and the audio parts.
4. The modem models, which should be their Wi-Fi siblings with the modem's nodes left unanswered, as on the 4S.

For each: 6.1.3 first (the 4S's best version, Substrate included), then 7.1.2, 8.4.1 and 9.3.5. Those bring firmwarekit's changes
for 7 to 9, which find their places by shape and may simply fit; `jbfit.py` and `cscheck.py` check them without a boot.

## What each step takes

**The same everywhere** (nothing to do): the AIC, IOP, NAND controller, display pipe, DSI, UART, I2C, USB and watchdog addresses
and interrupts, the battery gauge (bq27540 on uart5; the iPod has none), and Home and power on GPIO 0 and 1.

### 1. iPad2,1 (k93ap)

- **PMU:** a D1946 at i2c0 `0x3c` (the 4S: a D1881 at `0x74`). Not modelled. Start from `s5l8940_d1881.c`; its registers have to be
  read out of `AppleD1946PMU` in the iPad's kernel (the 4S's kernel doesn't have that driver). The first thing to break: the 4S's
  kernel panicked with no PMU answering. The kernel's halt, the clock and the wake buttons go through it.
- **Wi-Fi:** SDIO, `/arm-io/sdio` at `0x30000000`, interrupt `0x27`, reset on the PMU's GPIO 3. The iPad 1's card model
  (`ipod_touch_sdio.c`, a BCM4329) and `s5l8930_sdio.c` exist; missing is the A5's side: `iop_sdio_command` in `s5l8940_iop.c` is a stub
  that refuses everything. The A5's commands may have their arguments 8 bytes further on than the A4's, as its NAND's do. The
  chip's module string is in the iPad's kernel (guess: the BCM4329's family).
- **Touch:** `multi-touch,k94`, interrupt 0x15 as on the 4S, reset 0x1105. It needs an `MTSensorProfile`: `mt_profile_k48` (the iPad 1's)
  is the start; take the family and version from the `.mtprops` file on the iPad's system volume, then calibrate with taps.
- **Panel:** 1024x768, one pixel per point. Check first whether the scan is turned, as the iPad 1's is (`rotation: 270` in
  `kboot.rs`, `turned` in the app).
- **Buttons:** volume up 0x701, volume down 0x703, side switch 0x602 (3, 2 and 4 on the 4S); a magnet sensor for the cover on the PMU,
  (GPIO 0xe), which should read "open" (guess: closed puts the iPad to sleep).
- **Sensors:** compass i2c1 `0x0e`, gyro i2c2 `0x68`, light i2c2 `0x39`, new mounts (`orientation`); a proximity chip (ad7147, i2c1 `0x2c`)
  that can stay silent. The codec is the 4S's.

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

## Where the code assumes the 4S

- **Engine:** `n94.c` is one fixed board. Give it a table of boards, as `ipad1.c` has for the A4s (`{bus, address, type}` per chip, touch
  profile, pins, Wi-Fi), and register a machine per board. Do this first, with the 4S as its only row and unchanged.
- **firmwarekit:** `kboot::Board` (a new one per device: screen, `board_id`, model, `chip_id`), `is_a5`, `Board::of` and `for_board`, which
  **silently fall back to the iPad 1** for a name they don't know; `boot.rs` (`Board::N94` and `n94()`); `create::board_for`; and
  `N94Board`, which names `Hardware::N94` and `kboot::Board::n94()` directly. Only a phone has an IMEI (`adding_imei`).
  Board IDs: k93 4, k94 6, k95 2, k93a 6, p105 10, p106 12, p107 14, n78 0.
- **Install helpers:** `it_install` and `it_keybag` were only ever run on the 4S's ramdisks.
- **App:** `BoardFamily` and `Experimental` (`engine.cpp`), the board names (`library.cpp`), the order in the grid (`firmware.cpp`), and
  the skins (`skin.cpp`): the iPad 2 can start on `ipad.svg`; the iPod touch 5 and iPad mini need drawings.
- **Catalog:** one entry per firmware, shaped as the 4S's, with `status: untested` until it has started once.
- A new engine means a new `EngineVersion()`: existing save states stop loading, so gather engine changes into few releases.

## How to know a step is done

As on the 4S, for each board and version: it prepares, reaches the home screen, takes touch where the finger is, turns, shuts
down cleanly, starts a second time (`second.ps1`), has Wi-Fi, and `health.py` shows SpringBoard, backboardd, mediaserverd and wifid
running. Then the 4S again, since the code is shared.

## Tools for this (in `../iphone-4s/tools`)

```
a5fw.py keys iPad2,1                    which versions have every key
a5fw.py dt 10B329 iPad2,1 iPod5,1       their device trees into a5-work\dec\<product>-<build>.dt.bin (the eight 10B329 ones are there)
cmpdt.py REFERENCE OTHER...             what differs from the 4S's tree (dec\10B329\DeviceTree.bin)
dt.py TREE [NODE]                       a whole tree, or one node, as text
```
