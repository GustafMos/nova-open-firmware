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
> **No GameSir code or firmware is in this repository or its releases.** The image contains only this project's
> firmware and JieLi's Apache-2.0 SDK. Your pad keeps its own boot area, and the flasher always backs up your pad
> before writing anything.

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

The flasher also checks for you: it backs up the pad first and refuses to write anything unless the flash has the
Nova's layout and chip key.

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

## Tutorial (Windows, ready-made firmware)

You need a Windows PC, a USB-C **data** cable, and [Python](https://www.python.org/downloads/) 3.8 or newer
(during setup, tick *Add python.exe to PATH*). No building, no Linux.

> [!WARNING]
> **Flash-Nova is new and has not been tested on a real pad yet.** The firmware itself runs on the developer's
> Nova, but it was installed with the Linux tools, not with this Windows flasher. Try it at your own risk, and
> please [open an issue](https://github.com/GustafMos/nova-open-firmware/issues) to say whether it worked.

### 1. Download

From the [Releases](https://github.com/GustafMos/nova-open-firmware/releases) page, download
`nova-open-firmware-<version>-windows.zip` and unzip it somewhere, for example your Documents folder.

### 2. Put the pad in its USB loader

1. **Unplug** the cable and make sure the pad is **completely off**. The surest way: press the **reset pinhole**
   with a paperclip for about 2 seconds (this cuts the battery; the lights may flicker).
2. **Press the left stick in (L3) and keep holding it.**
3. **Plug the USB cable in** while still holding L3. Keep holding for about **5 seconds**.
4. The pad's **lights stay dark**. That's correct: it is now in the loader, and Windows sees a new
   *USB Mass Storage Device* (ID **4C4A:2342**). If the pad lights up and works as a controller instead, unplug
   and try again (it was not fully off, or L3 was let go too early). Windows may offer to format a disk: **say no**.

### 3. Flash

1. Double-click **`Flash-Nova.bat`** and allow it to run as administrator (the pad's loader is a USB disk that
   only an administrator can send raw commands to).
2. Read the warning and type `YES`. The first run sets up a small Python environment and downloads the flasher
   engine ([jl-uboot-tool](https://github.com/kagaimiq/jl-uboot-tool)) into a `.flasher` folder; this takes a
   minute.
3. Choose **1 (Flash the open firmware)**. It will:
   - back up the **whole** pad into the `backups` folder (read twice and compared),
   - check that it really is a GameSir Nova (flash layout and chip key); otherwise it stops without writing,
   - write **only** the app area (0x3000 to 0x7E000), read it back, and restart the pad only if every byte
     matches.

   If it says `VERIFY FAILED`, the pad is still in its loader: just choose 1 again.

**Keep the first backup** (`backups\nova_backup_<date>.bin`) safe: it is your stock firmware, with your pad's own
pairing data and calibration. Never share it.

### 4. Use it

- **Bluetooth**: hold **Home + Capture** for 3 s, then pair **Nova SI** in Windows Bluetooth settings. If you had
  paired the pad before, remove it in Windows first.
- **Cable**: plug it in and tap **Home + Capture** to switch the wired gamepad on.
- **Power off**: hold **Home** for 3 s, the lights go dark, let go.

### 5. Pad Pal (settings)

Needs [Python](https://www.python.org/downloads/) (for a tiny local web server) and Edge or Chrome (WebHID).

- Double-click route: right-click [`padpal/start-padpal.ps1`](padpal/start-padpal.ps1) → *Run with PowerShell*. It
  starts the server on `127.0.0.1:8765` (only your PC can reach it) and opens Pad Pal in its own window.
- Or by hand: `python -m http.server 8765 --bind 127.0.0.1` inside `padpal/`, then open
  `http://localhost:8765` in Edge. Edge can install it as an app (*Install this site as an app*).

Click **Connect** and pick **Nova SI** (pad on Bluetooth, or on the cable with the wired gamepad on). **Demo** mode
works without a pad.

### 6. Rumble tuner

1. Plug the pad in with the cable (it opens a USB serial port, the debug log).
2. Close anything else that uses that port (only one program can open it).
3. Open [`tools/nova/rumble_tuner.html`](tools/nova/rumble_tuner.html) in Edge or Chrome (Web Serial), click
   **Connect pad (COM port)** and pick the pad's port.
4. Pick Left / Right / Both, set centre, strength and frequency, press **Play**. The keyboard plays notes (F2 to
   A#6 sound best), and the MIDI panel plays a `.mid` file through the motors.

`tools/nova/nova_log.ps1` reads the same debug log from PowerShell
(`powershell -File tools\nova\nova_log.ps1 -Port COM3 -Cmd "status"`).

### 7. Updating over Bluetooth (once the open firmware is on)

Newer releases can go onto the pad without the cable and without the loader. The pad must be on and connected
("Nova SI", over Bluetooth or the cable). In PowerShell, in the repository folder:

```powershell
powershell -ExecutionPolicy Bypass -File tools\nova\nova_btupdate.ps1 nova_update.bin
```

`nova_update.bin` comes with each release (or `tools/nova/nova_mkupdate.py` makes it from a `nova_slotA.bin`). It
takes about 4 minutes. The pad writes the new firmware into its *other* flash bank, checks it there, and only then
switches over and restarts. If anything fails or the link drops, it keeps running the firmware it has. The pairing
stays. `-Info` shows the version on the pad.

### Going back to stock

Put the pad in its loader (step 2), run `Flash-Nova.bat` and choose **3 (Restore a backup)**, then pick your first
backup. It checks the backup comes from this very pad and writes its firmware back. Afterwards remove and re-pair
the pad in Windows Bluetooth.

### Building it yourself (advanced, Linux or WSL2)

```bash
sudo apt install -y git make python3-venv usbutils xz-utils
git clone https://github.com/GustafMos/nova-open-firmware && cd nova-open-firmware
fw-re/get-toolchain.sh                      # JieLi's compiler (hash-checked)
git clone --depth 1 https://github.com/Jieli-Tech/fw-AC63_BT_SDK ../fw-AC63_BT_SDK
git -C ../fw-AC63_BT_SDK fetch --depth 1 origin $(cat firmware/sdk/SDK_COMMIT)
git -C ../fw-AC63_BT_SDK checkout $(cat firmware/sdk/SDK_COMMIT)
tools/nova/build.sh                         # -> firmware/build/nova_slotA.bin
```

Clone inside the Linux home folder, not under `/mnt/c` (Windows line endings break the scripts). Then flash it
with `Flash-Nova.bat` from the repository's `tools/nova/` (it picks up `firmware/build/nova_slotA.bin`), or on
Linux:

```bash
fw-re/get-uboot-tool.sh
python3 -m venv fw-re/.jlpy && fw-re/.jlpy/bin/pip install pyyaml crcmod pycryptodomex tqdm
sudo fw-re/.jlpy/bin/python3 tools/nova/nova_flash.py flash firmware/build/nova_slotA.bin
```

(If it doesn't find the pad on Linux, run `sudo fw-re/jlflash.sh bind` once with the pad in its loader. In WSL,
hand the loader over first with `usbipd attach --wsl --busid <id>`.)

## Known issues

- Bluetooth timing depends on the PC's adapter: on a cheap USB adapter, and with Bluetooth headphones on the same
  adapter, reports can come in bursts with 20-40 ms gaps. The pad reads its sticks every 2 ms (a value is at
  most ~3 ms old when it is sent).
- Rumble works but is still being tuned. Very low notes (below about 87 Hz) give a harsh "attack" sound.
- The motion sensor is an unbranded MPU-6500-compatible part (WHO_AM_I 0x0F, the MPU-6500's register map,
  ±2000 °/s and ±4 g). Its axis directions in the SInput frame are not confirmed yet.
- Battery life and power settings are borrowed from the Cyclone 2 and not yet measured on the Nova. Charging is
  set to a conservative 200 mA.
- Xbox, DS4 and Switch modes come from upstream and have had little testing on the Nova.
- Coming from stock, or when a release notes that the HID descriptor changed, remove the pad from Windows Bluetooth
  and pair again. Bluetooth updates between releases keep the pairing.
- Tested on one pad so far (it shipped with stock firmware v43). If your Nova got an official update, its slot B
  holds that firmware; the flasher sets it aside after writing, so the pad boots what you flashed.
- **If a broken build crashes before it checks L3**, the L3 loader entry won't work. Then the only way back is the
  chip's ROM USB key ([`tools/usbkey-mega2560/`](tools/usbkey-mega2560/), needs an Arduino Mega and a cut USB
  cable). The flasher's checks (boot area untouched, read-back verify) make this unlikely, but not impossible.

More detail: [docs/nova/NOTES.md](docs/nova/NOTES.md) (what we learned) and [docs/nova/PINS.md](docs/nova/PINS.md)
(pin map).

## Repository layout

```
firmware/boards/nova/   the Nova board: pins, buttons, sticks, LEDs, rumble, IMU, power
firmware/               the firmware core (from c2-open-firmware), build and image tools
tools/nova/             Flash-Nova (Windows one-click flasher), nova_flash.py, build.sh, rumble tuner, log reader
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
