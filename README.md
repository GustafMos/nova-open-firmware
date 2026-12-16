# Nova open firmware

Open-source replacement firmware for the **GameSir Nova (T4n)** controller, plus **Pad Pal** (a settings app
that runs in your browser) and a **rumble tuner**. It is a port of
[muhchaudhary/c2-open-firmware](https://github.com/muhchaudhary/c2-open-firmware) (open firmware for the
GameSir Cyclone 2) to the Nova's hardware, built on JieLi's public, Apache-2.0 SDK.

> [!CAUTION]
> **Use at your own risk.** This replaces your controller's firmware. It can **brick your pad**, and doing it
> voids any warranty. It works on the developer's pad, but nobody can promise it works on yours. You alone are
> responsible for what happens to your controller.
>
> **Not affiliated with GameSir.** This is an independent hobby project. It is not made, endorsed or supported by
> GameSir or JieLi. "GameSir" and "Nova" are used only to say which hardware this runs on. Don't contact GameSir
> support about it.
>
> **No GameSir code or firmware is in this repository.** You make a backup of your own pad first; the build takes
> the parts it needs from that backup.

## Only for the GameSir Nova (T4n)

This firmware is **only** for the GameSir **Nova** (model **T4n**). It is **not** for the Nova **Lite**
(T4N Lite), the Nova HD, the T4 Pro, the Cyclone 2 or any other pad. Flashing it onto anything else will at best
fail and at worst brick it. Check all three before you start:

1. **Sticker** on the back: *Product GameSir-T4n*, *Model GameSir-T4N*, FCC ID *2AF9S-T4N*.
2. **Bluetooth name** with the stock firmware: turn the pad on with **Capture + Home** (pairing mode). It shows up
   on your PC or phone as **GameSir-Nova G**.
3. **Windows Bluetooth manufacturer** (after pairing it once): run this in PowerShell. The Nova shows
   `0x05D6` (Zhuhai Jieli Technology).

   ```powershell
   Get-ChildItem HKLM:\SYSTEM\CurrentControlSet\Services\BTHPORT\Parameters\Devices | ForEach-Object { $p = Get-ItemProperty $_.PSPath; if ($p.Name) { [pscustomobject]@{ Name = ([Text.Encoding]::UTF8.GetString($p.Name)).Trim([char]0); Manufacturer = '0x{0:X4}' -f $p.ManufacturerId } } }
   ```

The tools also check for you: the backup step tells you whether the flash has the Nova's layout, and the flasher
refuses to write a pad whose boot area doesn't match your backup.

## What you get

- **Steam / SDL gamepad** ([SInput](docs/sinput.md), shows up as **"Nova SI"**, `2E8A:10C6`): all buttons,
  both rumble motors, battery and charging. Over Bluetooth or the USB cable.
- **Other modes** from the upstream core: Xbox, DualShock 4 and Switch Pro (less tested on the Nova).
- **Lights**: colour, brightness and effects (steady, breathe, rainbow, off), saved on the pad.
- **Pad Pal** ([`padpal/`](padpal/)): a cute settings app for lights, sticks (dead zones, curves), triggers,
  buttons (remap, turbo) and the pad's Bluetooth name. No phone app needed.
- **Rumble tuner** ([`tools/nova/rumble_tuner.html`](tools/nova/rumble_tuner.html)): tune the motors live, play
  notes on a keyboard, or play MIDI files through the motors.
- The USB loader stays reachable: **L3 + plug in** works on this firmware too, so you can always flash again or go
  back to stock.

## Controls (this firmware)

| Combo | What it does |
|---|---|
| Home | power on |
| Home held 3 s | power off (the lights go dark; the pad turns off when you let go) |
| Home + Capture held 3 s | Bluetooth pairing mode |
| Home + Capture tapped, cable to a PC | wired gamepad on / off (without it, USB only charges and carries the debug log) |
| Home + X / Y / A / B held 3 s | mode: Xbox / Switch / Steam / DS4 (the pad restarts in the new mode) |
| Home + Menu (+) held 2 s, cable in | USB loader (for flashing) |
| L3 held while plugging in, pad off | USB loader (for flashing) |

## Tutorial

You need a Windows PC (or Linux), a USB-C data cable, and about an hour the first time. Flashing runs under Linux;
on Windows that means WSL2.

### 1. One-time setup (Windows)

In PowerShell **as administrator**:

```powershell
wsl --install -d Ubuntu
```

```powershell
winget install usbipd
```

Restart if asked, then open **Ubuntu** from the Start menu (it asks you to create a Linux user). In Ubuntu:

```bash
sudo apt update && sudo apt install -y git make python3-venv usbutils xz-utils
git clone https://github.com/GustafMos/nova-open-firmware ~/nova-open-firmware
cd ~/nova-open-firmware
fw-re/get-toolchain.sh                      # JieLi's compiler (hash-checked)
git clone --depth 1 https://github.com/Jieli-Tech/fw-AC63_BT_SDK ../fw-AC63_BT_SDK
git -C ../fw-AC63_BT_SDK fetch --depth 1 origin $(cat firmware/sdk/SDK_COMMIT)
git -C ../fw-AC63_BT_SDK checkout $(cat firmware/sdk/SDK_COMMIT)
fw-re/get-uboot-tool.sh                     # the flasher engine (kagaimiq/jl-uboot-tool)
python3 -m venv fw-re/.jlpy && fw-re/.jlpy/bin/pip install pyyaml crcmod pycryptodomex tqdm
```

Clone inside Ubuntu's home folder (as above), not under `/mnt/c`: Windows line endings break the build scripts.

### 2. Put the pad in its USB loader

1. **Unplug** the cable and make sure the pad is **completely off**. The surest way: press the **reset pinhole**
   with a paperclip for about 2 seconds (this cuts the battery; the lights may flicker).
2. **Press the left stick in (L3) and keep holding it.**
3. **Plug the USB cable in** while still holding L3. Keep holding for about **5 seconds**.
4. The pad's **lights stay dark**. That's correct: it is now in the loader. Windows sees a new
   *USB Mass Storage Device* with ID **4C4A:2342**. If the pad lights up and works as a controller instead, unplug
   and try again (it was not fully off, or L3 was let go too early).

Now hand the loader to Ubuntu. Keep an Ubuntu window open, then in PowerShell **as administrator**:

```powershell
usbipd list
```

Find the line with `4c4a:2342` and note its BUSID (for example `1-5`). Bind it once, then attach it:

```powershell
usbipd bind --busid 1-5
```

```powershell
usbipd attach --wsl --busid 1-5
```

Repeat only the `attach` each time you enter the loader again. (`lsusb` in Ubuntu should now list `4c4a:2342`.)

### 3. Back up your pad (do not skip this)

```bash
sudo tools/nova/nova_flash.sh backup ~/nova_backup.bin
```

It reads the whole 1 MB flash twice, compares the two reads, and checks the backup has the Nova's layout. If it
prints a warning that this doesn't look like a GameSir Nova, **stop here**. Copy the backup somewhere safe on
Windows too:

```bash
cp ~/nova_backup.bin /mnt/c/Users/YOUR_WINDOWS_NAME/Documents/
```

This file is the only way back to your stock firmware, and it holds your pad's own pairing data and calibration.
Never share it. Then leave the loader: `sudo tools/nova/nova_flash.sh reset`.

### 4. Build

```bash
tools/nova/build.sh ~/nova_backup.bin
```

This compiles the firmware and makes `firmware/build/nova_image_slotA.bin`. Your backup supplies the chip key and
the pad's own boot area, so the result only fits your pad.

### 5. Flash

Enter the loader again (step 2, including `usbipd attach`), then:

```bash
sudo NOVA_BACKUP=~/nova_backup.bin tools/nova/nova_flash.sh write firmware/build/nova_image_slotA.bin
```

The flasher first checks the pad is the one your backup came from, writes **only** the app area
(0x3000 to 0x7E000), reads it back, and restarts the pad only if every byte matches. On `WRITE VERIFIED` the pad
boots the new firmware. If verify fails, it stays in the loader: just run the same command again.

### 6. Use it

- **Bluetooth**: hold **Home + Capture** for 3 s, then pair **Nova SI** in Windows Bluetooth settings. If you had
  paired the pad before, remove it in Windows first.
- **Cable**: plug it in and tap **Home + Capture** to switch the wired gamepad on.
- **Power off**: hold **Home** for 3 s, the lights go dark, let go.

### 7. Pad Pal (settings)

Needs [Python](https://www.python.org/downloads/) (for a tiny local web server) and Edge or Chrome (WebHID).

- Double-click route: right-click [`padpal/start-padpal.ps1`](padpal/start-padpal.ps1) → *Run with PowerShell*. It
  starts the server on `127.0.0.1:8765` (only your PC can reach it) and opens Pad Pal in its own window.
- Or by hand: `python -m http.server 8765 --bind 127.0.0.1` inside `padpal/`, then open
  `http://localhost:8765` in Edge. Edge can install it as an app (*Install this site as an app*).

Click **Connect** and pick **Nova SI** (pad on Bluetooth, or on the cable with the wired gamepad on). **Demo** mode
works without a pad.

### 8. Rumble tuner

1. Plug the pad in with the cable (it opens a USB serial port, the debug log).
2. Close anything else that uses that port (only one program can open it).
3. Open [`tools/nova/rumble_tuner.html`](tools/nova/rumble_tuner.html) in Edge or Chrome (Web Serial), click
   **Connect pad (COM port)** and pick the pad's port.
4. Pick Left / Right / Both, set centre, strength and frequency, press **Play**. The keyboard plays notes (F2 to
   A#6 sound best), and the MIDI panel plays a `.mid` file through the motors.

`tools/nova/nova_log.ps1` reads the same debug log from PowerShell
(`powershell -File tools\nova\nova_log.ps1 -Port COM3 -Cmd "status"`).

### Going back to stock

Enter the loader (step 2), then:

```bash
sudo NOVA_BACKUP=~/nova_backup.bin tools/nova/nova_flash.sh restore
```

This writes your backup's own app area back. Afterwards remove and re-pair the pad in Windows Bluetooth.

## Known issues

- Stick values go through the SDK's round-robin ADC scan, so a reading can be up to ~16 ms old. A faster,
  board-owned sampling loop is planned.
- Rumble works but is still being tuned. Very low notes (below about 87 Hz) give a harsh "attack" sound.
- The motion sensor answers but is an unidentified part (WHO_AM_I 0x0F); gyro support is basic.
- Battery life and power settings are borrowed from the Cyclone 2 and not yet measured on the Nova. Charging is
  set to a conservative 200 mA.
- Xbox, DS4 and Switch modes come from upstream and have had little testing on the Nova.
- After a firmware update, remove the pad from Windows Bluetooth and pair again (the HID descriptor can change).
- **If a broken build crashes before it checks L3**, the L3 loader entry won't work. Then the only way back is the
  chip's ROM USB key ([`tools/usbkey-mega2560/`](tools/usbkey-mega2560/), needs an Arduino Mega and a cut USB
  cable). The flasher's checks (boot area untouched, read-back verify) make this unlikely, but not impossible.

More detail: [docs/nova/NOTES.md](docs/nova/NOTES.md) (what we learned) and [docs/nova/PINS.md](docs/nova/PINS.md)
(pin map).

## Repository layout

```
firmware/boards/nova/   the Nova board: pins, buttons, sticks, LEDs, rumble, IMU, power
firmware/               the firmware core (from c2-open-firmware), build and image tools
tools/nova/             build.sh, nova_flash.sh (backup / check / write / restore), rumble tuner, log reader
padpal/                 Pad Pal, the settings web app
docs/nova/              Nova notes and pin map
README.c2.md            the upstream Cyclone 2 README (the C2 parts of this repository are upstream's)
```

## Credits

- **[muhchaudhary/c2-open-firmware](https://github.com/muhchaudhary/c2-open-firmware)**: the firmware core, image
  tools and flasher this port is built on (Apache-2.0). Everything Cyclone 2 in this repository is theirs.
- **[JieLi fw-AC63_BT_SDK](https://github.com/Jieli-Tech/fw-AC63_BT_SDK)** (Apache-2.0), fetched at build time.
- **[kagaimiq/jl-uboot-tool](https://github.com/kagaimiq/jl-uboot-tool)** (MIT), the flasher engine, fetched at
  setup time.
- **[Hand Held Legend](https://handheldlegend.com)** for SInput.
- **[Kenney](https://kenney.nl)** for the UI Pack and Input Prompts used in Pad Pal (CC0).

## Licence

Apache-2.0 ([`LICENSE`](LICENSE)), the same as upstream and the SDK. See [`LICENSING.md`](LICENSING.md) and
[`NOTICE`](NOTICE). Kenney assets in `padpal/assets/kenney/` are CC0 (their `License.txt` files).
