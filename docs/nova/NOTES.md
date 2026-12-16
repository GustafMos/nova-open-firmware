# GameSir Nova (T4n): what we learned

A summary of the research behind the Nova port (December 2026). Pins are in [PINS.md](PINS.md).

## Identifying the pad
- Sticker: Product **GameSir-T4n**, Model **GameSir-T4N**, FCC ID **2AF9S-T4N**. Sold as "GameSir Nova"
  (e.g. "GameSir Nova Multiplatform"). The stock firmware's client code is **GSN-P-B** ("T4N (B Version)").
- Classic Bluetooth name (Capture + Home pairing): **GameSir-Nova G**. Windows records the Bluetooth
  manufacturer as **0x05D6 = Zhuhai Jieli Technology** (Device Manager / registry `BTHPORT\Devices\<mac>`,
  `ManufacturerId`), LMP version 0x0A (BT 5.1), Device ID VID 0x3537 PID 0x1046.
- **Not the same pad as the Nova Lite / T4N Lite** (JieLi AC695X, 512 KB flash, a different firmware and
  layout). This firmware is only for the Nova (T4n).

## Chip and flash
- JieLi **BR23** family, 1 MB SPI NOR (ID 0xEB6014). The USB loader identifies as `BR23UBOOT1.00`.
- Flash layout (stock): JLFS header at 0, uboot.boot 0xC0, isd_config 0x20A8, slot A directory head 0x3000
  (app area 0x3020), slot B directory head 0x7E000, VM 0xFA000 (16 KB), BTIF 0xFE000, key_mac 0xFF000.
  Dual-bank: the pad runs slot A.
- Our image keeps the pad's own 0..0x3000 (header, uboot.boot, isd_config) byte for byte and replaces slot A only.
  The app is linked at 0x1E000C0 (`CONFIG_APP_AT_C0`) so the stock uboot finds it. Slot A is encrypted with the
  Nova's chip key 0x5F0F, the model's key (the same on every Nova, not per pad), so one image
  fits all Novas.

## USB loader (how to flash)
- Pad off and unplugged, hold **L3** (press the left stick in), plug the USB cable in: the lights stay dark and
  the PC sees **4C4A:2342** "USB Mass Storage Device" (the JieLi loader). This matches GameSir's own manual for
  firmware recovery. The stock firmware checks PC05 (L3) with 5 V present at boot.
- This firmware keeps the same entry, and adds two more: Home + Menu (+) held 2 s with USB connected, and the
  `boot` command on the USB debug log.
- The flasher engine is kagaimiq's jl-uboot-tool (fetched, not in this repository).

## Stock USB modes (for reference)
- XInput 045E:028E, Switch Pro 057E:2009, Android 3537:1046 (cycled with - and + held 2 s on stock).
  None exposes a vendor or DFU interface; stock updates go over Bluetooth from GameSir's phone app.

## This firmware on the Nova
- Identity: **"Nova SI"**, SInput 2E8A:10C6 (SDL / Steam pick their driver by that ID). Modes from the
  upstream core: Home + X Xbox, Home + Y Switch, Home + A Steam, Home + B DS4 (held 3 s; the pad restarts).
- Home + Capture tapped with a USB host: gamepad over the cable on/off (otherwise USB carries only the debug log).
  Home + Capture held 3 s: Bluetooth pairing.
- Home held 3 s: LEDs go dark, the pad turns off on release.
- Debug log: a USB serial (CDC) port, 115200. Commands include `status`, `pins`, `port`, `led R G B`,
  `rumble L R MS`, `rmbcfg CENTRE GAIN HZ`, `rmbset M PCT`, `imu`, `boot` (enter the loader).
  `tools/nova/nova_log.ps1` reads it on Windows.
- Settings over WebHID (upstream's config protocol) plus Nova additions: `led_r/led_g/led_b` (0x20-0x22),
  `led_brightness` (0x23), `led_effect` (0x24: steady / breathe / rainbow / off), Bluetooth rename.
  Pad Pal (`padpal/`) is the UI.
- Bluetooth: after a firmware update that changes the HID descriptor, remove the pad in Windows and pair again.

## Known gaps
- Sticks are read through the SDK's round-robin ADC scan, so a stick value can be up to ~16 ms old. A
  board-owned ADC sequence is the planned fix.
- Rumble works but is still being tuned; very low notes (below ~87 Hz) give a harsh attack sound.
- The motion sensor answers on I2C (address 0x68) but its WHO_AM_I (0x0F) is not a known part; support is basic.
- Charge current is set to a conservative 200 mA; the stock value was not read.
- Battery life and power values are the Cyclone 2's until measured on the Nova.
