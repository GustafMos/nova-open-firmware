# GameSir Nova (T4n) pin map

Worked out by reading the stock firmware's behaviour (function addresses below are in the stock app, XIP
0x1E000C0) and then checked on a pad running this firmware. Globals base 0x5770. Status as of 2026-12-16:
everything in the firmware's `firmware/boards/nova/nova_pins.h` works on the developer's pad unless noted.

GPIO register layout (BR23): PORTx base OUT+0, IN+4, DIR+8, DIE+12, PU+16, PD+20.
PORTA 0x1E5000, PORTB 0x1E5040, PORTC 0x1E5080, PORTD 0x1E50C0.

## Buttons: direct reads in the key scan fn 0x1E02D32 (key mask [0x5770+508])
All pull-up inputs, low = pressed, unless noted. Bit names are NOT the Lite's: 0x400 is L3 on the Nova
(GameSir manual: hold L3 + plug USB = upgrade mode; code: PC05 -> 0x400 gates the USB loader).

| pin  | bit      | button (from the XInput report builder 0x1E04526, bit table 0x1E185DB) |
|------|----------|----------------------------|
| PA14 | 0x1      | Y |
| PA15 | 0x2      | B |
| PC00 | 0x4      | A |
| PA13 | 0x8      | X |
| PA03 | 0x10     | LB |
| PA04 | 0x20     | RB |
| PA06 | 0x40     | LT (digital, report 0/255) |
| PA10 | 0x80     | RT (digital) |
| PB11 | 0x100    | View / Back / minus |
| PB08 | 0x200    | Menu / Start / plus |
| PC05 | 0x400    | L3 (also the USB-loader key) |
| PC04 | 0x800    | R3 (!! PC04 is also the IMU I2C SCL, see below: shared or board variant) |
| PA11 | 0x1000   | D-pad LEFT (hat code at 0x1E08FD6) |
| PC01 | 0x2000   | D-pad DOWN |
| PA08 | 0x4000   | D-pad RIGHT |
| PA02 | 0x8000   | D-pad UP |
| PA07 | 0x10000  | Home / Guide (XInput bit 10); also [+852] |= 1 |
| PC07 | 0x20000  | debounced long-press key (counter b[+49]); XInput bit 11: likely Capture (circle) |
| PC03 | 0x80000  | active HIGH input (!! also IMU I2C SDA) |
| -    | 0x40000  | set when b[+896] != 0 (not a pin) |
Alternate ABXY table at 0x1E185E7 (Nintendo layout swap).
Upper bits 0x1000000..0x40000000 are used in pairs as axis-direction flags (fn 0x1E04C4E), likely D-pad/stick digital.

## USB loader (confirmed on the pad)
Pad off, hold L3, plug USB -> 4C4A:2342 "BR23UBOOT1.00". Code: boot init 0x1E09F44 reads PC05; with USB online
flag b[+892] -> "usb_updatasub()" -> 0x1E03A4C (writes 0xAF/0xFF, JL_SYSTEM reset |= 0x10).

## Outputs, sticks, LEDs, motion sensor
- **RGB LEDs = addressable (WS2812-style) on SPI2**: fn 0x1E04A62 turns each colour bit into an SPI byte
  0x7C (1) / 0x60 (0); fn 0x1E04A88 sets the SPI2 baud from the clock and DMA-sends 16 bytes; setup fn 0x1E049EA
  routes SPI2 out on pin 26 = **PB10** (IOMAP CON1 bit 16 cleared, SPI2->CON = 0x4021). Not the sticks.
- **Sticks: SDK ADC scan** (fn 0x1E03B8C, adc_get_value 0x1E03A64, 2-sample average): ch5 = PB01 -> h[0x5BCC+0]
  (XInput LX), ch0 = PA01 -> LY, ch7 = PB04 -> RX, ch1 = PA05 -> RY. VBAT = AD_CH_VBAT (0x50000F). No analog triggers.
- **Rumble**: fn 0x1E0F164(left 0..255, right 0..255): soft PWM, period 200 - v*100/255; motor 1 = **PB06**, motor 2 =
  **PA09** (OUT bits toggled; both driven low at init 0x1E095EA).
- **IMU (gyro/accel)**: bit-banged I2C, SDA = **PC03**, SCL = **PC04**, address 0x68 (0xD0/0xD1). WHO_AM_I 0x75 then
  two drivers: ICM-42xxx style (0x76 bank, 0x4E PWR_MGMT0 = 0x0F, 0x4F gyro cfg, 0x50 accel cfg, 0x52) or MPU-6500 style
  (0x6B reset/clock, 0x19 = 1, 0x1A = 3, 0x1B = 0x18 2000 dps, 0x1C = 0x10 8 g, 0x1D = 2). read_reg 0x1E0F3C2,
  write_reg 0x1E0F428.
- **PB03 = supply of the LED chain and the IMU, active high** (confirmed: nothing lights and the IMU does not
  answer until PB03 is high). The chain is 8 LEDs, colour order RGB, 6 MHz SPI bit rate.
- Charger detect: the chip's own LDO5V detect (PMU reg 161 bit 5 = VBUS). Wake-up from soft-off: Home (PA07 falling)
  and 5 V.
- Rumble (confirmed working in this firmware): both motors are driven from MCPWM. Motor 1 (left) = enable PB06 +
  PWM ch0 H on PA00; motor 2 (right) = enable PA09 + PWM ch1 L on PB02. The enable pins alone only give a short
  kick; the PWM timer must actually run (the SDK's `mcpwm_set_duty(0)` stops it, so the firmware restarts it after
  init). Stock drives the duty from a 10 kHz-class timer ISR around a centre value (stock: centre 4000/10000, gain
  40, f = 200 - pct Hz). The debug log commands `rmbcfg CENTRE GAIN HZ` and `rmbset M PCT` and
  `tools/nova/rumble_tuner.html` expose this.
- Open: PA02 / PA11 / PC01 are also driven at stock init although they are D-pad inputs here; PB00 does nothing
  visible.
