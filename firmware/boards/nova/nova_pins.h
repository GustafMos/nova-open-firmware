/*
 * nova_pins.h: the GameSir Nova (T4n, stock client code GSN-P-B, "T4N (B
 * Version)") pin map, worked out from the stock firmware's behaviour
 * (addresses below are in the stock app, XIP 0x1E000C0; notes in
 * docs/nova/PINS.md). IO_PORTx_nn / AD_CH_* names are the SDK's (br23).
 *
 * Unlike the Lite (boards/t4n): no key matrix, every key has its own pin;
 * the triggers are digital; there is a motion sensor and a WS2812-style RGB
 * chain. Mostly confirmed on a pad running this firmware (2026-12-16).
 */
#ifndef NOVA_PINS_H
#define NOVA_PINS_H

/* ---- Buttons: one pin each, pull-up, low = pressed ------------------------
 * From the stock key scan (key mask at [0x5770+508]) and the XInput report
 * builder 0x1E04526 (bit table 0x1E185DB) that turns the mask into the
 * report. Sure for the pins and the face / shoulder / menu names. */
#define NOVA_KEY_Y          IO_PORTA_14     /* mask 0x1 */
#define NOVA_KEY_B          IO_PORTA_15     /* 0x2 */
#define NOVA_KEY_A          IO_PORTC_00     /* 0x4 */
#define NOVA_KEY_X          IO_PORTA_13     /* 0x8 */
#define NOVA_KEY_LB         IO_PORTA_03     /* 0x10 */
#define NOVA_KEY_RB         IO_PORTA_04     /* 0x20 */
#define NOVA_KEY_LT         IO_PORTA_06     /* 0x40: digital trigger */
#define NOVA_KEY_RT         IO_PORTA_10     /* 0x80: digital trigger */
#define NOVA_KEY_VIEW       IO_PORTB_11     /* 0x100: View / Back / minus */
#define NOVA_KEY_MENU       IO_PORTB_08     /* 0x200: Menu / Start / plus */
#define NOVA_KEY_L3         IO_PORTC_05     /* 0x400; also the stock USB-loader key at boot */
#define NOVA_KEY_R3         IO_PORTC_04     /* 0x800; shares the pin with the IMU's SCL (below) */
#define NOVA_KEY_LEFT       IO_PORTA_11     /* 0x1000 */
#define NOVA_KEY_DOWN       IO_PORTC_01     /* 0x2000 */
#define NOVA_KEY_RIGHT      IO_PORTA_08     /* 0x4000 */
#define NOVA_KEY_UP         IO_PORTA_02     /* 0x8000 */
#define NOVA_KEY_HOME       IO_PORTA_07     /* 0x10000: Home, also the power key */
#define NOVA_KEY_CAPTURE    IO_PORTC_07     /* 0x20000: debounced long-press key, likely Capture */
/* PC03 (mask 0x80000) is read active high and is also the IMU's SDA: open. */

/* ---- Sticks: hall sensors on the ADC (stock fn 0x1E03B8C, 2-sample average).
 * Sure for the pins and channels; directions open. */
#define NOVA_LX             IO_PORTB_01
#define NOVA_LY             IO_PORTA_01
#define NOVA_RX             IO_PORTB_04
#define NOVA_RY             IO_PORTA_05
#define NOVA_LX_CH          AD_CH_PB1
#define NOVA_LY_CH          AD_CH_PA1
#define NOVA_RX_CH          AD_CH_PB4
#define NOVA_RY_CH          AD_CH_PA5
/* Battery: the chip's own VBAT (AD_CH_VBAT). */

/* ---- Rumble: two motors, each an ENABLE pin (high = on, stock fn
 * 0x1E0F164) and a DRIVE pin on MCPWM, 250 kHz, its duty moved as a
 * triangle wave by a timer interrupt (stock TIMER3 ISR 0x1E39072; see
 * gamepad_nova.c). Motor 1 (stock's first argument): enable PB06, drive
 * PA00 = MCPWM ch0 H. Motor 2: enable PA09, drive PB02 = MCPWM ch1 L.
 * Which motor is the big one: open. */
#define NOVA_MOTOR_L        IO_PORTB_06     /* enable */
#define NOVA_MOTOR_R        IO_PORTA_09     /* enable */
#define NOVA_MOTOR_L_DRIVE  IO_PORTA_00     /* MCPWM ch0 H */
#define NOVA_MOTOR_R_DRIVE  IO_PORTB_02     /* MCPWM ch1 L */

/* ---- RGB: a chain of WS2812-style LEDs on SPI2's DO, port A = PB10 (stock
 * fn 0x1E049EA: IOMAP CON1 bit 16 cleared, SPI2->CON 0x4021; 8 LEDs x 24
 * bytes in fn 0x1E04A62's callers). Which LED is where: open. */
#define NOVA_LED_DO         IO_PORTB_10
/* The chain's supply switch, active high (stock init 0x1E097E4 drives it
 * high; 2026-12-15: high lit the chain, low darkened it). It seems to feed
 * the motion sensor too (WHO_AM_I changed with it). */
#define NOVA_LED_PWR        IO_PORTB_03
#define NOVA_LED_COUNT      8

/* ---- Motion sensor: bit-banged I2C at 0x68, SDA PC03, SCL PC04 (stock
 * read_reg 0x1E0F3C2 / write_reg 0x1E0F428); stock knows two parts by
 * WHO_AM_I (0x75): an ICM-42xxx and an MPU-6500. Not driven yet by this
 * firmware: both pins stay pull-up inputs, R3 read on PC04. */
#define NOVA_IMU_SDA        IO_PORTC_03
#define NOVA_IMU_SCL        IO_PORTC_04

/* ---- Power: 5 V is the chip's own LDO5V detect (P3_LDO5V_CON bit 5, as
 * stock), the battery charges from the chip's own charger (stock has the
 * SDK's charge.c events). Player / status LEDs: open (stock sets PB00 and
 * PB03 up as outputs at init). */

#endif
