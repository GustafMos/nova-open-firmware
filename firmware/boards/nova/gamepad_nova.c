/*
 * gamepad_nova.c: the GameSir Nova (T4n) as a gamepad (the board interface
 * in core/gamepad.h): one pin per key, digital triggers, the hall sticks on
 * the ADC, the two rumble motors, the RGB chain and the battery. Pins:
 * nova_pins.h (read from the stock app, not yet checked on a running pad).
 * The motion sensor: nova_imu.c.
 */
#include "system/includes.h"
#include "app_config.h"

#ifdef CONFIG_BOARD_NOVA

#include "asm/adc_api.h"
#include "asm/mcpwm.h"
#include "asm/power/p33.h"
#include "asm/charge.h"
#include "syscfg_id.h"
#include "nova_pins.h"
#include "gamepad.h"
#include "gp_log.h"
#include "stick_axis.h"
#include "erm_rumble.h"
#include "battery_adc.h"
#include "ws2812_spi.h"
#include "gp_motion.h"
#include "nova_imu.h"
#include "gp_rumble.h"

extern u8 nova_boot_rst_src, nova_boot_wkup_pnd, nova_boot_home;  /* board_nova.c */

/* ---- Identity -------------------------------------------------------------
 * Rumble, as stock v49 does it (2026-12-16, read from fn 0x1E0F164, the
 * freq/duty fn 0x1E0F11E, the TIMER3 ISR 0x1E39072 and the MCPWM set-up at
 * 0x1E099C6; the float ops there are pi32v2 FPU instructions objdump
 * doesn't know, "3f e5 .."):
 *  - each motor has an ENABLE pin, held high while it runs (PB06, PA09: the
 *    pins we drove before, which alone only gave ticks), and
 *  - a DRIVE pin on MCPWM at 250 kHz, edge aligned: motor 1 = channel 0 /
 *    timer 0, H output PA00; motor 2 = channel 1 / timer 1, L output PB02.
 *  - A 80 kHz TIMER3 interrupt moves each duty as a triangle wave around
 *    40 %: duty = 4000 +- 40 * pct (1/10000), pct = amp * 100 / 255, at
 *    f = 200 - pct Hz (stock's maths; its timer runs 4 % slower than it
 *    assumes, so really 0.96 x that: ~192 Hz light .. ~96 Hz full).
 * Here: the same waveform from a 10 kHz TIMER3 interrupt (nova_rumble_*),
 * enable pins as stock. The level table is unused (ERM_EXT). */
static const struct erm_motor nova_motors[2] = {
    { NOVA_MOTOR_L, pwm_ch0, pwm_timer0, { { 0 } }, ERM_EXT },
    { NOVA_MOTOR_R, pwm_ch1, pwm_timer1, { { 0 } }, ERM_EXT },
};

#define NOVA_RUMBLE_HZ       10000           /* waveform update rate (stock 80 kHz) */
#define NOVA_RUMBLE_CENTRE   4000            /* duty around which it swings, 1/10000 */

static const u8 nova_drive_pin[2] = { NOVA_MOTOR_L_DRIVE, NOVA_MOTOR_R_DRIVE };
static PWM_CH_REG *nova_rmb_ch[2];
static PWM_TIMER_REG *nova_rmb_tmr[2];
static volatile u32 nova_rmb_inc[2];         /* phase step per interrupt, 0 = off */
static volatile u16 nova_rmb_amp[2];         /* swing, 1/10000 */
static u32 nova_rmb_phase[2];
static volatile u32 nova_rmb_irqs;           /* for the log: interrupts so far */
/* Tuning from the log (`rmbcfg CENTRE GAIN HZ`): stock 4000 / 40 / 0 (0 =
 * stock's f = 0.96 x (200 - pct)). GAIN = swing per percent, 1/10000. */
static volatile u16 nova_rmb_centre = NOVA_RUMBLE_CENTRE;
static u16 nova_rmb_gain = 40;
static u16 nova_rmb_hz;

PWM_CH_REG *get_pwm_ch_reg(pwm_ch_num_type index);                        /* cpu/br23/mcpwm.c */
PWM_TIMER_REG *get_pwm_timer_reg(pwm_timer_num_type index);

static inline void nova_rmb_duty(int i, u32 duty)
{
    u32 cmp = nova_rmb_tmr[i]->tmr_pr * duty / 10000;   /* as the SDK's mcpwm_set_duty: both compares */
    nova_rmb_ch[i]->ch_cmpl = cmp;
    nova_rmb_ch[i]->ch_cmph = cmp;
}

___interrupt AT_VOLATILE_RAM_CODE
static void nova_rumble_isr(void)
{
    JL_TIMER3->CON |= BIT(14);                           /* pending clear, as stock */
    nova_rmb_irqs++;
    for (int i = 0; i < 2; i++) {
        u32 inc = nova_rmb_inc[i];
        if (!inc) {
            continue;
        }
        u32 ph = nova_rmb_phase[i] += inc;
        /* Triangle: first half of the cycle above the centre, second half
         * below (stock: up, down, then the same mirrored). */
        u32 x = ph << 1;                                 /* position in the half cycle */
        u32 t = (x & 0x80000000) ? ~x : x;               /* 0 .. 2^31, up then down */
        u32 d = (u32) nova_rmb_amp[i] * (t >> 15) >> 16; /* 0 .. amp */
        u32 c = nova_rmb_centre;
        u32 v = ph & 0x80000000 ? (c > d ? c - d : 0) : c + d;
        nova_rmb_duty(i, v > 10000 ? 10000 : v);
    }
}

static void nova_rumble_timer(int on)
{
    static u8 running;
    if (on == running) {
        return;
    }
    running = on;
    if (on) {
        JL_TIMER3->CON = 0;
        JL_TIMER3->CNT = 0;
        JL_TIMER3->PRD = clk_get("lsb") / 4 / NOVA_RUMBLE_HZ;   /* prescale 4 (CON bits 4-7 = 1), as stock */
        JL_TIMER3->CON = BIT(14) | 0x11;                 /* count mode, /4 */
    } else {
        JL_TIMER3->CON = BIT(14);
    }
}

void erm_ext_init(int i, const struct erm_motor *m)
{
    gpio_direction_output(m->pin, 0);                    /* enable off */
    struct pwm_platform_data pd = {
        .frequency = 250000,                             /* stock */
        .pwm_ch_num = m->ch,
        .pwm_timer_num = m->timer,
        .duty = 0,
        .pwm_aligned_mode = pwm_edge_aligned,
        .h_pin = i == 0 ? nova_drive_pin[0] : (u8) -1,   /* stock: ch0 H = PA00, ch1 L = PB02 */
        .l_pin = i == 1 ? nova_drive_pin[1] : (u8) -1,
        .complementary_en = 0,
    };
    mcpwm_init(&pd);
    nova_rmb_ch[i] = get_pwm_ch_reg(m->ch);
    nova_rmb_tmr[i] = get_pwm_timer_reg(m->timer);
    nova_rmb_duty(i, 0);
    /* The SDK's mcpwm_init leaves a 0 % channel's timer stopped (erm_rumble.c:
     * "mcpwm_set_duty would stop it at 0 % or 100 %") and the ISR only writes
     * the compares: tuning 2026-12-16 felt only the enable pins' edges, never
     * the waveform. Keep the timer counting and the output attached. */
    nova_rmb_tmr[i]->tmr_con |= 0b01;                    /* running, count up */
    nova_rmb_ch[i]->ch_con0 |= i == 0 ? BIT(2) : BIT(3); /* H_EN (ch0, PA00) / L_EN (ch1, PB02) */
    if (i == 0) {
        request_irq(IRQ_TIME3_IDX, 3, nova_rumble_isr, 0);
    }
}

void erm_ext_set(int i, u8 amp)
{
    u32 pct = (u32) amp * 100 / 255;
    if (!pct) {
        nova_rmb_inc[i] = 0;
        nova_rmb_duty(i, 0);
        gpio_write(nova_motors[i].pin, 0);                 /* enable off */
    } else {
        /* stock: f = 200 - pct "Hz" on a timer 4 % slower than it assumes */
        u32 f100 = nova_rmb_hz ? nova_rmb_hz * 100u : (200 - pct) * 96;   /* Hz x 100 */
        nova_rmb_amp[i] = nova_rmb_gain * pct;
        nova_rmb_inc[i] = (u32)((u64) f100 * 0x100000000ULL / (100ULL * NOVA_RUMBLE_HZ));
        gpio_write(nova_motors[i].pin, 1);                 /* enable on */
    }
    nova_rumble_timer(nova_rmb_inc[0] || nova_rmb_inc[1]);
}

const struct gp_board_info gp_board_info = {
    .name = GP_PRODUCT_NAME,
    .sinput = {
        .features = { 0xff, 0x02 },     /* as the C2's: rumble, player LEDs, accel, gyro, sticks, triggers; RGB */
        .gamepad_type = 3,              /* SDL_GAMEPAD_TYPE_XBOXONE */
        .face_style = 0x20,             /* ABXY */
        .accel_g = 4,
        .gyro_dps = 2048,               /* 16 per dps after nova_imu.c rescales the part's 16.4 */
        .button_mask = { 0xff, 0x3f, 0x0f, 0x00 },   /* ABXY + d-pad; L3 R3 LB RB LT RT; Start Back Guide Capture */
    },
    /* Eight RGB LEDs on one chain; which is where is open: slot 0 as Home,
     * 1-4 as the player LEDs until the pad has been looked at. */
    /* Slots 0-7: the chain (stick rings and the shell's glow). Slots 8-11:
     * the four-light bar by the M button, top to bottom, plain pins (below). */
    .leds = { .count = NOVA_LED_COUNT + 4, .home = 0, .player = { 8, 9, 10, 11 }, .dock = GP_LED_NONE },
    .motors = nova_motors,
};

/* ---- Buttons: one pin per key, pull-up (board_nova.c), low = pressed. ---- */
static const struct {
    u8 pin, button;
} nova_keys[] = {
    { NOVA_KEY_A, GP_BTN_SOUTH }, { NOVA_KEY_B, GP_BTN_EAST },
    { NOVA_KEY_X, GP_BTN_WEST }, { NOVA_KEY_Y, GP_BTN_NORTH },
    { NOVA_KEY_UP, GP_BTN_UP }, { NOVA_KEY_DOWN, GP_BTN_DOWN },
    { NOVA_KEY_LEFT, GP_BTN_LEFT }, { NOVA_KEY_RIGHT, GP_BTN_RIGHT },
    { NOVA_KEY_L3, GP_BTN_L3 }, { NOVA_KEY_R3, GP_BTN_R3 },
    { NOVA_KEY_LB, GP_BTN_L1 }, { NOVA_KEY_RB, GP_BTN_R1 },
    { NOVA_KEY_LT, GP_BTN_L2 }, { NOVA_KEY_RT, GP_BTN_R2 },
    { NOVA_KEY_MENU, GP_BTN_START }, { NOVA_KEY_VIEW, GP_BTN_BACK },
    { NOVA_KEY_HOME, GP_BTN_GUIDE }, { NOVA_KEY_CAPTURE, GP_BTN_CAPTURE },
};

static volatile u32 nova_buttons;                       /* the last read, for the stick click hold */

/* Port input registers read once each: all keys in a few bus reads, so
 * the scan costs next to nothing at any report rate. */
/* D-pad Up / Left / Down share their pins with three of the four middle
 * LEDs (2026-12-16, driven low one by one: PA02 = bottom, PA11 = 2nd from
 * the top, PC01 = 3rd; Right PA08 none): a pressed key grounds the pin and lights
 * its LED. As stock (init 0x1E09774.., 0x1E07EA8..): the pins are outputs
 * held high (LEDs off) and are inputs only for the moment of a read. */
#define NOVA_DPAD_A          (BIT(2) | BIT(11))         /* PA02 Up, PA11 Left */
#define NOVA_DPAD_C          BIT(1)                     /* PC01 Down */
static u8 nova_bar;                                       /* the player bar: bit k = light k (top first) lit */

/* The bar's pins as nova_bar says: off = output high; lit = input with the
 * weak pull-down, not output low, so the LED gets a fraction of the current
 * (full drive was too bright, 2026-12-16). Bar: PB00, PA11, PC01, PA02. */
static void nova_bar_pins(void)
{
    u32 la = ((nova_bar & BIT(1)) ? BIT(11) : 0) | ((nova_bar & BIT(3)) ? BIT(2) : 0);
    u32 lb = (nova_bar & BIT(0)) ? BIT(0) : 0;
    u32 lc = (nova_bar & BIT(2)) ? BIT(1) : 0;
    u32 ma = NOVA_DPAD_A, mb = BIT(0), mc = NOVA_DPAD_C;
    JL_PORTA->PU &= ~ma; JL_PORTB->PU &= ~mb; JL_PORTC->PU &= ~mc;
    JL_PORTA->OUT |= ma; JL_PORTB->OUT |= mb; JL_PORTC->OUT |= mc;
    JL_PORTA->PD = (JL_PORTA->PD & ~ma) | la;
    JL_PORTB->PD = (JL_PORTB->PD & ~mb) | lb;
    JL_PORTC->PD = (JL_PORTC->PD & ~mc) | lc;
    JL_PORTA->DIR = (JL_PORTA->DIR & ~ma) | la;
    JL_PORTB->DIR = (JL_PORTB->DIR & ~mb) | lb;
    JL_PORTC->DIR = (JL_PORTC->DIR & ~mc) | lc;
}

u32 gp_board_buttons(void)
{
    OS_ENTER_CRITICAL();                                 /* the port registers are shared (LEDs, motors) */
    JL_PORTA->PD &= ~NOVA_DPAD_A;
    JL_PORTC->PD &= ~NOVA_DPAD_C;
    JL_PORTA->PU |= NOVA_DPAD_A;
    JL_PORTC->PU |= NOVA_DPAD_C;
    JL_PORTA->DIR |= NOVA_DPAD_A;                        /* inputs, pulled up: a pressed key pulls low */
    JL_PORTC->DIR |= NOVA_DPAD_C;
    for (volatile int d = 0; d < 40; d++);              /* a few us for the pin to follow */
    u32 in[3] = { JL_PORTA->IN, JL_PORTB->IN, JL_PORTC->IN };
    nova_bar_pins();                                     /* back to the bar's state */
    OS_EXIT_CRITICAL();
    u32 b = 0;
    for (int i = 0; i < ARRAY_SIZE(nova_keys); i++) {
        u8 p = nova_keys[i].pin;
        if (!(in[p / 16] & BIT(p % 16))) {
            b |= GP_BIT(nova_keys[i].button);
        }
    }
    nova_buttons = b;
    return b;
}

/* ---- Sticks: hall sensors on the ADC (10-bit). Values are open until the
 * pad runs this firmware: the config below assumes a rest near mid-scale
 * and roughly +-350 counts of travel, and learns the rest of it (the core's
 * calibration stores it). Directions: NOVA_INVERT, bit per axis LX LY RX RY.
 *
 * Latency: the SDK's ADC scan (every 2 ms) first converts the four sticks
 * back to back (~1 ms, chained in the ADC interrupt: firmware/sdk/
 * patch_sdk.py "stick burst"), then its own one channel (battery, ...).
 * Each report takes the mean of the bursts since the one before (one or
 * two), so a stick value is at most ~3 ms old. Before, the sticks went
 * round with the SDK's other channels: up to ~12 ms. */
#define NOVA_INVERT          0x0
/* Up on the Nova's Y sensors reads positive; the core (SDL's way) wants up
 * negative (checked 2026-12-16 over SInput: both Y axes were upside down).
 * Flipped on the output, so the stored calibration (raw counts) still fits. */
#define NOVA_FLIP_OUT        (BIT(1) | BIT(3))
static const u32 nova_stick_ch[4] = { NOVA_LX_CH, NOVA_LY_CH, NOVA_RX_CH, NOVA_RY_CH };
static const struct stick_axis_cfg nova_stick_cfg = {
    /* span0: the travel assumed until a bigger one is seen or calibrated.
     * Measured 2026-12-16: 159-190 counts each way on every axis; with 350
     * a full push read ~0.56. */
    .span0 = 170, .margin = 25, .lo = 150, .hi = 873, .still = 20, .recentre = 16,
    .avg = 1,                           /* the bursts' mean is the smoothing */
};
static struct stick_axis nova_axes[4];
static u16 nova_stick_raw[4];
static u8 nova_stick_ok;
static u16 nova_burst[4];               /* this report's stick values (the bursts' mean) */
extern void gp_adc_burst_set(const u32 *ch, int n);
extern int gp_adc_burst_take(u16 *out);

static void nova_sticks_init(void)
{
    static const char *const name[4] = { "LX", "LY", "RX", "RY" };
    for (int i = 0; i < 4; i++) {
        stick_axis_init(&nova_axes[i], name[i], &nova_stick_cfg);
    }
    gp_adc_burst_set(nova_stick_ch, 4);
}

/* Snap-back: a stick let go from a push springs past the centre and reads a
 * short push the other way (2026-12-16: scrolling right and letting go
 * scrolled one step left). For NOVA_SNAP_MS after an axis comes back from
 * past NOVA_SNAP_FROM, readings on the other side below NOVA_SNAP_PASS read
 * as the centre; a deliberate full push the other way still goes through,
 * and the window ends once the stick has been back on the near side or at
 * rest. No delay when the stick isn't let go. */
#define NOVA_SNAP_FROM      16384       /* the push it springs back from: past half */
#define NOVA_SNAP_PASS      22000       /* the other way, this far is meant (~2/3) */
#define NOVA_SNAP_MS        60
static struct {
    s8 side;                            /* the side last pushed past NOVA_SNAP_FROM, 0: none */
    u32 t_push;                         /* when it last was */
    u32 t_cross;                        /* when it came back through the centre (0: not yet) */
} nova_snap[4];
u16 nova_snap_count;                    /* rebounds swallowed (the "snap" log command) */

static int nova_snap_filter(int i, int v)
{
    u32 now = gp_ms();
    typeof(nova_snap[0]) *s = &nova_snap[i];
    if (v >= NOVA_SNAP_FROM || v <= -NOVA_SNAP_FROM) {
        s->side = v > 0 ? 1 : -1;
        s->t_push = now;
        s->t_cross = 0;
        return v;
    }
    if (!s->side) {
        return v;
    }
    int across = s->side > 0 ? v < 0 : v > 0;
    if (!s->t_cross) {
        if (now - s->t_push > 150) {                     /* eased back slowly: not a snap */
            s->side = 0;
            return v;
        }
        if (across || v == 0) {
            s->t_cross = now;                            /* back through the centre */
        }
    }
    if (s->t_cross && now - s->t_cross > NOVA_SNAP_MS) {
        s->side = 0;                                     /* the window is over */
        return v;
    }
    if (across && v < NOVA_SNAP_PASS && v > -NOVA_SNAP_PASS) {
        nova_snap_count++;
        return 0;                                        /* the rebound */
    }
    return v;
}

/* Rest re-centring: the stick centres move with the supply (2026-12-17:
 * calibrated on the cable, on battery all four read ~31 counts high at rest,
 * ~20 % of the travel). After boot and whenever 5 V comes or goes, the
 * first moment all four axes lie still (each within NOVA_REST_JITTER for
 * NOVA_REST_MS) and near their centre (NOVA_REST_NEAR) becomes the centre.
 * Gives up after NOVA_REST_GIVEUP_MS without such a moment. The spans stay. */
#define NOVA_REST_JITTER    4
#define NOVA_REST_NEAR      60
#define NOVA_REST_MS        400
#define NOVA_REST_GIVEUP_MS 20000
static u8 nova_rest_want = 1;           /* look for a rest moment */
static s8 nova_rest_5v = -1;            /* 5 V when last looked */
static u32 nova_rest_t0, nova_rest_start;
static u16 nova_rest_lo[4], nova_rest_hi[4];
static u32 nova_rest_sum[4], nova_rest_n;

static void nova_rest_poll(const u16 *raw)
{
    u32 now = gp_ms();
    s8 p = gp_board_usb_power() ? 1 : 0;
    if (p != nova_rest_5v) {
        nova_rest_5v = p;
        nova_rest_want = 1;
        nova_rest_start = now;
        nova_rest_n = 0;
    }
    if (!nova_rest_want) {
        return;
    }
    if (now - nova_rest_start > NOVA_REST_GIVEUP_MS) {
        nova_rest_want = 0;
        gp_log("sticks: no rest moment to re-centre on (%s)", p ? "5 V" : "battery");
        return;
    }
    for (int i = 0; i < 4; i++) {
        if (nova_axes[i].phase != STICK_READY || raw[i] <= 1) {
            nova_rest_n = 0;
            return;
        }
    }
    int moved = !nova_rest_n;
    for (int i = 0; i < 4 && !moved; i++) {
        u16 lo = MIN(nova_rest_lo[i], raw[i]), hi = MAX(nova_rest_hi[i], raw[i]);
        s32 d = (s32)raw[i] - nova_axes[i].centre;
        if (hi - lo > 2 * NOVA_REST_JITTER || d > NOVA_REST_NEAR || d < -NOVA_REST_NEAR) {
            moved = 1;
        }
    }
    if (moved) {
        for (int i = 0; i < 4; i++) {
            nova_rest_lo[i] = nova_rest_hi[i] = raw[i];
            nova_rest_sum[i] = 0;
        }
        nova_rest_n = 0;
        nova_rest_t0 = now;
    }
    for (int i = 0; i < 4; i++) {
        nova_rest_lo[i] = MIN(nova_rest_lo[i], raw[i]);
        nova_rest_hi[i] = MAX(nova_rest_hi[i], raw[i]);
        nova_rest_sum[i] += raw[i];
    }
    nova_rest_n++;
    if (now - nova_rest_t0 >= NOVA_REST_MS) {
        for (int i = 0; i < 4; i++) {
            s32 c = (nova_rest_sum[i] + nova_rest_n / 2) / nova_rest_n;
            gp_log("sticks: %s centre %d -> %d (%s)", nova_axes[i].name, (int)nova_axes[i].centre, (int)c,
                   p ? "5 V" : "battery");
            nova_axes[i].centre = c;
            nova_axes[i].centre_frac = 0;
        }
        nova_rest_want = 0;
    }
}

static int nova_axis(int i, u32 buttons)
{
    if (i == 0) {
        gp_adc_burst_take(nova_burst);                   /* once per report, for all four */
        nova_rest_poll(nova_burst);
    }
    u16 v = nova_burst[i];
    if (v <= 1) {
        return 0;                                        /* not sampled yet */
    }
    if (NOVA_INVERT & BIT(i)) {
        v = 1023 - v;
    }
    nova_stick_raw[i] = v;
    nova_stick_ok |= BIT(i);
    if (buttons & GP_BIT(i < 2 ? GP_BTN_L3 : GP_BTN_R3)) {
        stick_axis_hold(&nova_axes[i]);                   /* clicked: don't learn the push */
    }
    int out = stick_axis_read(&nova_axes[i], v);
    if (NOVA_FLIP_OUT & BIT(i)) {                        /* after calibration: it stays in raw counts */
        out = out <= -32767 ? 32767 : -out;
    }
    return nova_snap_filter(i, out);
}

/* ---- Battery: the chip's own VBAT through its internal 1:4 divider, and
 * the chip's own charger (charge.c, run by gp_main.c's charge events). The
 * tables are the C2's (also a single Li-ion cell) until this pad has been
 * logged. */
static u8 nova_charged;                                 /* the charger said full (CHARGE_EVENT_CHARGE_FULL) */

/* gp_main.c, on the SDK's charge events. */
void gp_board_charge_event(int event)
{
    if (event == CHARGE_EVENT_CHARGE_FULL) {
        nova_charged = 1;
    } else if (event == CHARGE_EVENT_LDO5V_IN || event == CHARGE_EVENT_LDO5V_OFF) {
        nova_charged = 0;
    }
}

static const struct battery_point nova_on_battery[] = {
    { 4128, 100 }, { 4052, 95 }, { 4023, 90 }, { 3985, 85 }, { 3940, 80 },
    { 3904, 75 }, { 3872, 70 }, { 3831, 65 }, { 3781, 60 }, { 3727, 55 },
    { 3685, 50 }, { 3656, 45 }, { 3631, 40 }, { 3614, 35 }, { 3595, 30 },
    { 3573, 25 }, { 3549, 20 }, { 3516, 15 }, { 3474, 10 }, { 3432, 5 },
    { 3318, 0 },
};
static const struct battery_point nova_charging[] = {
    { 4203, 99 }, { 4185, 90 }, { 4167, 80 }, { 4149, 70 }, { 4113, 60 },
    { 4075, 50 }, { 3969, 40 }, { 3875, 30 }, { 3826, 20 }, { 3751, 10 },
    { 3604, 0 },
};
static int nova_charge_full(void)
{
    return nova_charged;
}

static const struct battery_adc_cfg nova_battery = {
    .adc_ch = GP_BATTERY_ADC_CH, .divider = GP_BATTERY_DIVIDER,
    .on_battery = nova_on_battery, .on_battery_n = ARRAY_SIZE(nova_on_battery),
    .charging = nova_charging, .charging_n = ARRAY_SIZE(nova_charging),
    .charger_done = nova_charge_full,
    .hold_mv = 4150, .hold_updates = 600,
    .warn_mv = 3400, .off_mv = 3300,
};
static u8 nova_battery_on;

static void nova_battery_init(void)
{
    if (!nova_battery_on) {                               /* also in charging mode, which skips gp_board_start */
        nova_battery_on = 1;
        battery_adc_init(&nova_battery);
    }
}

/* ---- RGB: the WS2812-style chain on SPI2 (ws2812_spi.c, WS2812_SPI set in
 * board_nova_cfg.h); board_nova.c routes the pin. No separate LED supply
 * found: "off" just keeps them dark. */
static u8 nova_led_on = 1;

/* The player bar: four LEDs on plain pins, lit when the pin is low. Three
 * pins are also D-pad keys (gp_board_buttons reads them for a moment and
 * puts this state back). Top to bottom: PB00 (stock drives it with the
 * others at init 0x1E0A540), PA11 Left, PC01 Down, PA02 Up
 * (checked by eye 2026-12-16). */
static void nova_bar_show(void)
{
    OS_ENTER_CRITICAL();
    nova_bar_pins();
    OS_EXIT_CRITICAL();
}

void gp_board_led_send(const u8 (*rgb)[3], int n)
{
    u8 bar = 0;
    for (int k = 0; k < 4 && NOVA_LED_COUNT + k < n; k++) {
        const u8 *c = rgb[NOVA_LED_COUNT + k];
        if (nova_led_on && (c[0] | c[1] | c[2])) {
            bar |= BIT(k);
        }
    }
    if (bar != nova_bar) {
        nova_bar = bar;
        nova_bar_show();
    }
    if (nova_led_on) {
        ws2812_spi_send(rgb, n < NOVA_LED_COUNT ? n : NOVA_LED_COUNT);
    }
}

/* The supply stays on while the pad runs: it also feeds the IMU. Off only
 * at power-down (gp_board_power_down, board_set_soft_poweroff). */
void gp_board_led_power(int on)
{
    static const u8 dark[NOVA_LED_COUNT][3];
    nova_led_on = 1;
    if (on) {
        gpio_direction_output(NOVA_LED_PWR, 1);
    } else {
        ws2812_spi_send(dark, NOVA_LED_COUNT);
        nova_bar = 0;
        nova_bar_show();
    }
    nova_led_on = on;
}

/* ---- The board interface -------------------------------------------------- */
/* Bring-up commands on the debug log:
 *   pins          the three ports' input registers and the keys as read
 *   imu           WHO_AM_I, reads / failures, the last raw sample
 *   led R G B     every LED of the chain to one colour, past the core
 *   ledbaud HZ    the chain's SPI bit rate (stock 6 MHz) */
int gp_log_board_command(const char *cmd)
{
    if (!strcmp(cmd, "pins")) {
        gp_log("pins: A %04x B %04x C %04x | keys %06x | 5V %d", (unsigned)(JL_PORTA->IN & 0xffff),
               (unsigned)(JL_PORTB->IN & 0xffff), (unsigned)(JL_PORTC->IN & 0xffff),
               (unsigned)gp_board_buttons(), gp_board_usb_power());
        return 1;
    }
    if (!strcmp(cmd, "snap")) {
        gp_log("snap: %u stick rebounds swallowed", (unsigned)nova_snap_count);
        return 1;
    }
    if (!strcmp(cmd, "imu")) {
        gp_log("imu: who %02x reads %u fails %u | acc %d %d %d gyr %d %d %d", nova_imu_who(),
               (unsigned)nova_imu_reads, (unsigned)nova_imu_fails, nova_imu_raw[0], nova_imu_raw[1],
               nova_imu_raw[2], nova_imu_raw[3], nova_imu_raw[4], nova_imu_raw[5]);
        return 1;
    }
    if (!strncmp(cmd, "imureg ", 7)) {                   /* imureg R: one register, R in decimal */
        int r = 0;
        for (const char *q = cmd + 7; *q >= '0' && *q <= '9'; q++) {
            r = r * 10 + (*q - '0');
        }
        u8 v = 0;
        int ok = nova_imu_read_reg(r, &v);
        gp_log("imu: reg %02x = %02x%s", r, v, ok ? "" : " (no ack)");
        return 1;
    }
    if (!strcmp(cmd, "imuinit")) {
        nova_imu_init();
        return 1;
    }
    if (!strncmp(cmd, "imuhb ", 6) || !strncmp(cmd, "out ", 4)) {
        /* imuhb N: the IMU bus's half-bit delay; out PIN LEVEL: drive a pin
         * (0..47 = PA00..PC15) as an output, to find a supply enable */
        int v[2] = { 0, 0 };
        const char *q = cmd + (cmd[0] == 'i' ? 6 : 4);
        for (int k = 0; k < 2; k++) {
            while (*q == ' ') {
                q++;
            }
            while (*q >= '0' && *q <= '9') {
                v[k] = v[k] * 10 + (*q++ - '0');
            }
        }
        if (cmd[0] == 'i') {
            nova_imu_hb = v[0] ? v[0] : 60;
            gp_log("imu: half bit %u", (unsigned)nova_imu_hb);
        } else if (v[0] < 48) {
            gpio_direction_output(v[0], v[1] ? 1 : 0);
            gp_log("out: pin %d = %d", v[0], v[1] ? 1 : 0);
        }
        return 1;
    }
    if (!strncmp(cmd, "rumble ", 7)) {                   /* rumble L R MS: both motors through the core, 0..255 */
        int v[3] = { 0, 0, 0 };
        const char *q = cmd + 7;
        for (int k = 0; k < 3; k++) {
            while (*q == ' ') {
                q++;
            }
            while (*q >= '0' && *q <= '9') {
                v[k] = v[k] * 10 + (*q++ - '0');
            }
        }
        gp_rumble_set_timed(v[0] > 255 ? 255 : v[0], v[1] > 255 ? 255 : v[1], v[2] ? v[2] : 1000);
        gp_log("rumble: %d %d for %d ms (timer3 PRD %u CON %04x, %u interrupts so far; lsb %u Hz)",
               v[0], v[1], v[2] ? v[2] : 1000, (unsigned)JL_TIMER3->PRD, (unsigned)JL_TIMER3->CON,
               (unsigned)nova_rmb_irqs, (unsigned)clk_get("lsb"));
        return 1;
    }
    if (!strncmp(cmd, "rmbcfg ", 7) || !strncmp(cmd, "rmbset ", 7)) {
        /* rmbcfg CENTRE GAIN HZ: waveform (stock 4000 40 0; GAIN 0 = steady
         * duty CENTRE). rmbset M PCT: drive motor M (0/1) at PCT now, no host
         * needed (0 = off). */
        int v[3] = { 0, 0, 0 };
        const char *q = cmd + 7;
        for (int k = 0; k < 3; k++) {
            while (*q == ' ') {
                q++;
            }
            while (*q >= '0' && *q <= '9') {
                v[k] = v[k] * 10 + (*q++ - '0');
            }
        }
        if (cmd[3] == 'c') {
            nova_rmb_centre = v[0] > 10000 ? 10000 : v[0];
            nova_rmb_gain = v[1] > 200 ? 200 : v[1];
            nova_rmb_hz = v[2] > 2000 ? 2000 : v[2];
        } else if (v[0] < 2) {
            int pct = v[1] > 100 ? 100 : v[1];
            erm_ext_set(v[0], pct * 255 / 100);
        }
        gp_log("rmb: centre %u gain %u hz %u | inc %u %u amp %u %u | irqs %u",
               (unsigned)nova_rmb_centre, (unsigned)nova_rmb_gain, (unsigned)nova_rmb_hz,
               (unsigned)nova_rmb_inc[0], (unsigned)nova_rmb_inc[1],
               (unsigned)nova_rmb_amp[0], (unsigned)nova_rmb_amp[1], (unsigned)nova_rmb_irqs);
        for (int i = 0; i < 2; i++) {                    /* the PWM's own state: is it running? */
            gp_log("rmb: pwm%d tmr_con %08x pr %u cnt %u | ch_con0 %08x con1 %08x cmph %u cmpl %u", i,
                   (unsigned)nova_rmb_tmr[i]->tmr_con, (unsigned)nova_rmb_tmr[i]->tmr_pr,
                   (unsigned)nova_rmb_tmr[i]->tmr_cnt, (unsigned)nova_rmb_ch[i]->ch_con0,
                   (unsigned)nova_rmb_ch[i]->ch_con1, (unsigned)nova_rmb_ch[i]->ch_cmph,
                   (unsigned)nova_rmb_ch[i]->ch_cmpl);
        }
        return 1;
    }
    if (!strcmp(cmd, "port")) {                          /* the motor pins' registers and their PWM channels */
        gp_log("port: A out %04x dir %04x die %04x hd %04x | B out %04x dir %04x die %04x hd %04x",
               (unsigned)JL_PORTA->OUT, (unsigned)JL_PORTA->DIR, (unsigned)JL_PORTA->DIE, (unsigned)JL_PORTA->HD,
               (unsigned)JL_PORTB->OUT, (unsigned)JL_PORTB->DIR, (unsigned)JL_PORTB->DIE, (unsigned)JL_PORTB->HD);
        return 1;
    }
    if (!strncmp(cmd, "led ", 4)) {
        int v[3] = { 0, 0, 0 };
        const char *q = cmd + 4;
        for (int k = 0; k < 3; k++) {                    /* three decimal numbers */
            while (*q == ' ') {
                q++;
            }
            while (*q >= '0' && *q <= '9') {
                v[k] = v[k] * 10 + (*q++ - '0');
            }
        }
        int r = v[0], g = v[1], b = v[2];
        static u8 f[NOVA_LED_COUNT][3];
        for (int i = 0; i < NOVA_LED_COUNT; i++) {
            f[i][0] = r; f[i][1] = g; f[i][2] = b;
        }
        ws2812_spi_send(f, NOVA_LED_COUNT);
        gp_log("led: %d %d %d on %d LEDs, SPI2 CON %08x BAUD %u", r, g, b, NOVA_LED_COUNT,
               (unsigned)JL_SPI2->CON, (unsigned)JL_SPI2->BAUD);
        return 1;
    }
    if (!strncmp(cmd, "ledbaud ", 8)) {
        u32 hz = 0;
        for (const char *q = cmd + 8; *q >= '0' && *q <= '9'; q++) {
            hz = hz * 10 + (*q - '0');
        }
        if (hz >= 1000000 && hz <= 12000000) {
            ws2812_baud = hz;
        }
        gp_log("led: bit rate %u Hz", (unsigned)ws2812_baud);
        return 1;
    }
    return 0;
}

void gp_board_start(void)
{
    gp_log("boot: nova rst_src %02x wkup_pnd %02x", nova_boot_rst_src, nova_boot_wkup_pnd);
    nova_imu_init();
    nova_battery_init();
    nova_sticks_init();
}

/* The part's axes into SInput's frame: NOVA_IMU_AXES picks, per SInput
 * axis X Y Z, the part's axis (0..2) and a sign; identity until the pad
 * has been tilted with the "imu" command's raw values. */
static const s8 nova_imu_axes[3] = { 1, 2, 3 };         /* +1 = part X, -1 = -X, +2 = Y ... */

static s16 nova_axis_pick(const s16 *v, s8 m)
{
    s16 x = v[(m < 0 ? -m : m) - 1];
    return m < 0 ? gp_neg(x) : x;
}

void gp_board_tick(void)
{
    s16 r[6];
    if (nova_imu_poll(r)) {
        s16 acc[3], gyr[3];
        for (int i = 0; i < 3; i++) {
            acc[i] = nova_axis_pick(r, nova_imu_axes[i]);
            gyr[i] = nova_axis_pick(r + 3, nova_imu_axes[i]);
        }
        gp_motion_update(acc, gyr);
    }
}

void gp_board_read(struct gp_state *s)
{
    u32 b = nova_buttons;                                 /* raw, not the host's remapped s->buttons */
    s->lx = nova_axis(0, b);
    s->ly = nova_axis(1, b);
    s->rx = nova_axis(2, b);
    s->ry = nova_axis(3, b);
    s->lt = (b & GP_BIT(GP_BTN_L2)) ? 32767 : -32768;   /* digital triggers */
    s->rt = (b & GP_BIT(GP_BTN_R2)) ? 32767 : -32768;
    memcpy(s->imu, gp_motion, sizeof(s->imu));
}

void gp_board_raw(struct gp_raw *r)
{
    memcpy(r->stick, nova_stick_raw, sizeof(r->stick));
    r->stick_ok = nova_stick_ok;
    r->trig[0] = r->trig[1] = 0;                         /* digital triggers: no raw value */
}

void gp_board_cal_apply(const struct gp_cal *c, u8 clear)
{
    OS_ENTER_CRITICAL();                                 /* the tick reads these */
    for (int i = 0; i < 4; i++) {
        if (c->valid & GP_CAL_STICKS) {
            stick_axis_set_cal(&nova_axes[i], c->stick_centre[i], c->stick_pos[i], c->stick_neg[i]);
        } else if (clear & GP_CAL_STICKS) {
            stick_axis_clear_cal(&nova_axes[i]);
        }
    }
    OS_EXIT_CRITICAL();
}

void gp_board_battery(struct gp_battery *b)
{
    nova_battery_init();
    battery_adc_update(gp_board_charge_power(), b);
}

int gp_board_usb_power(void)
{
    return LDO5V_DET_GET();                              /* the chip's own 5 V detect, as stock */
}

void gp_board_dock_poll(void)
{
}

int gp_board_docked(void)
{
    return 0;                                            /* no dock for this pad */
}

int gp_board_charge_power(void)
{
    return gp_board_usb_power();
}

int gp_board_charger_pin(void)
{
    return -1;                                           /* no charger status pin known */
}

void gp_board_power_down(void)
{
    gp_board_led_power(0);
    gpio_direction_output(NOVA_LED_PWR, 0);              /* LEDs and IMU unpowered while off */
}

/* Woken from off by USB 5 V alone: not the Home key's wake (port 1), Home
 * not held, 5 V there. P3_WKUP_PND reads 0xFF after a flash / cold start,
 * so those boot normally. */
#define NOVA_WKUP_HOME       BIT(1)

int gp_board_woken_by_usb_only(void)
{
    u8 w = nova_boot_wkup_pnd;
    return w != 0xff && !(w & NOVA_WKUP_HOME) && gpio_read(NOVA_KEY_HOME) && LDO5V_DET_GET();
}

/* Started with no Home press and no 5 V: not a real power-on. After a Home
 * power-off the pad came back on by itself, unplugged, breathing as "not
 * connected" (2026-12-16). As stock, it takes Home to turn on: Home must be
 * down as the chip comes up or within NOVA_WAKE_HOME_MS after; otherwise
 * straight back off. A cable (flashing, charging) always lets it start. */
#define NOVA_WAKE_HOME_MS    500

/* ---- Power record: why the last run ended, kept in flash (VM id
 * NOVA_PWR_VM, after Switch mode's bonds). gp_power_off marks a clean off
 * (gp_board_power_note); every boot reads it and starts a new one. A run
 * that ended without one (a reset: watchdog, crash, brown-out) isn't a
 * "stray wake" to send back off: on battery the pad went off a second into
 * a game with rumble (2026-12-16), while the reset itself was the fault.
 * The log shows the last run, and the last unexpected reset, at boot. */
#define NOVA_PWR_VM          250
#define NOVA_PWR_MAGIC       0xA7
struct nova_pwr_rec {
    u8 magic, clean_off, rst_src, wkup_pnd;     /* this run's start (P33 regs) */
    u8 por_src, resets, bad_rst_src, bad_por_src;   /* resets: unexpected ones so far */
    u32 jl_rst, bad_jl_rst;                     /* JL_RST->SRC at the start of this run / of the bad one */
    u16 off_mv, bad_mv;                         /* battery at the clean off / at the bad boot */
    char why[12];                               /* gp_power_off's reason */
};
extern u8 power_reset_src;                      /* cpu/br23/setup.c */
static struct nova_pwr_rec nova_pwr;
static u8 nova_pwr_last_clean = 1;              /* no record yet: as before */
static u8 nova_pwr_done;

static void nova_pwr_boot(void)
{
    if (nova_pwr_done) {
        return;
    }
    nova_pwr_done = 1;
    struct nova_pwr_rec r;
    int ok = syscfg_read(NOVA_PWR_VM, &r, sizeof(r)) == sizeof(r) && r.magic == NOVA_PWR_MAGIC;
    if (!ok) {
        memset(&r, 0, sizeof(r));
        r.clean_off = 1;
    }
    r.why[sizeof(r.why) - 1] = 0;
    u32 jl = JL_RST->SRC;
    gp_log("power: last run (rst %02x wk %02x por %02x src %08x) ended %s%s, %u mV",
           r.rst_src, r.wkup_pnd, r.por_src, (unsigned)r.jl_rst,
           !ok ? "unknown (no record)" : r.clean_off ? "with power off: " : "WITHOUT a power off (reset)",
           ok && r.clean_off ? r.why : "", r.off_mv);
    gp_log("power: this boot rst %02x wk %02x por %02x src %08x home %u 5V %u",
           nova_boot_rst_src, nova_boot_wkup_pnd, power_reset_src, (unsigned)jl, nova_boot_home,
           LDO5V_DET_GET() ? 1 : 0);
    nova_pwr_last_clean = !ok || r.clean_off;
    if (!nova_pwr_last_clean) {
        r.resets++;
        r.bad_rst_src = nova_boot_rst_src;
        r.bad_por_src = power_reset_src;
        r.bad_jl_rst = jl;
        r.bad_mv = battery_adc_mv();
    }
    if (r.resets) {
        gp_log("power: %u unexpected resets so far; last: rst %02x por %02x src %08x, %u mV",
               r.resets, r.bad_rst_src, r.bad_por_src, (unsigned)r.bad_jl_rst, r.bad_mv);
    }
    r.magic = NOVA_PWR_MAGIC;
    r.clean_off = 0;
    r.rst_src = nova_boot_rst_src;
    r.wkup_pnd = nova_boot_wkup_pnd;
    r.por_src = power_reset_src;
    r.jl_rst = jl;
    r.off_mv = 0;
    memset(r.why, 0, sizeof(r.why));
    nova_pwr = r;
    syscfg_write(NOVA_PWR_VM, &nova_pwr, sizeof(nova_pwr));
}

/* gp_power_off, before the soft-off: a clean end of this run. */
void gp_board_power_note(const char *why)
{
    nova_pwr_boot();
    nova_pwr.clean_off = 1;
    nova_pwr.off_mv = battery_adc_mv();
    strncpy(nova_pwr.why, why, sizeof(nova_pwr.why) - 1);
    syscfg_write(NOVA_PWR_VM, &nova_pwr, sizeof(nova_pwr));
}

int gp_board_spurious_wake(void)
{
    nova_pwr_boot();
    if (LDO5V_DET_GET() || nova_boot_home) {
        return 0;
    }
    if (!nova_pwr_last_clean) {
        gp_log("boot: the last run ended in a reset, not a power off: starting");
        return 0;
    }
    for (int t = 0; t < NOVA_WAKE_HOME_MS; t += 10) {
        if (!gpio_read(NOVA_KEY_HOME)) {
            return 0;
        }
        os_time_dly(1);                                  /* 10 ms */
    }
    return 1;
}

void gp_board_poll(void)
{
}

int gp_board_status(char *buf, int len)
{
    return snprintf(buf, len, "sticks %u %u %u %u | imu %02x %u/%u | bat %u mV%s%s",
                    nova_stick_raw[0], nova_stick_raw[1], nova_stick_raw[2], nova_stick_raw[3],
                    nova_imu_who(), (unsigned)nova_imu_fails, (unsigned)nova_imu_reads,
                    (unsigned)battery_adc_mv(), gp_board_usb_power() ? " 5V" : "", nova_charged ? " full" : "");
}

#endif
