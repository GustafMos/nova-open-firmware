/* erm_rumble.c: see erm_rumble.h. Duty is set through mcpwm_set_duty(ch,
 * timer, d), as stock (C2 0x1E46020). */
#include "system/includes.h"
#include "erm_rumble.h"

#define ERM_MAX             2

PWM_CH_REG *get_pwm_ch_reg(pwm_ch_num_type index);                        /* cpu/br23/mcpwm.c */
PWM_TIMER_REG *get_pwm_timer_reg(pwm_timer_num_type index);
void mcpwm_set_duty(pwm_ch_num_type pwm_ch, pwm_timer_num_type timer_ch, u16 duty);

static const struct erm_motor *erm;
static u8  erm_n;
static u16 erm_ms[ERM_MAX];             /* time since the motor started (kick) */
static u16 erm_duty[ERM_MAX];           /* last duty set, 0 = detached */

/* ch_con0 bits (cpu/br23/mcpwm.c): H_EN, L_EN, H_INV, L_INV */
#define ERM_EN(m)           ((m)->flags & ERM_PIN_L ? BIT(3) : BIT(2))
#define ERM_INV(m)          ((m)->flags & ERM_PIN_L ? BIT(5) : BIT(4))
#define ERM_IDLE(m)         ((m)->flags & ERM_ACTIVE_LOW ? 1 : 0)

void erm_rumble_init(const struct erm_motor *m, int n)
{
    erm = m;
    erm_n = n > ERM_MAX ? ERM_MAX : n;
    for (int i = 0; i < erm_n; i++) {
        if (m[i].flags & ERM_EXT) {
            erm_ext_init(i, &m[i]);
            continue;
        }
        if (m[i].flags & ERM_GPIO) {
            gpio_direction_output(m[i].pin, ERM_IDLE(&m[i]));
            gpio_set_hd(m[i].pin, 1);                    /* strong drive for the motor's switch */
            continue;
        }
        if (!m[i].flags) {                               /* one motor per channel, H output, active high (C2) */
            struct pwm_platform_data pd = {
                .frequency = 25000,
                .pwm_ch_num = m[i].ch,
                .pwm_timer_num = m[i].timer,
                .duty = 0,
                .pwm_aligned_mode = pwm_edge_aligned,
                .h_pin = m[i].pin,
                .l_pin = (u8) -1,
                .complementary_en = 1,
            };
            mcpwm_init(&pd);
            get_pwm_ch_reg(m[i].ch)->ch_con0 &= ~BIT(2);    /* H_EN off: pin is GPIO (low) */
            gpio_direction_output(m[i].pin, 0);
            continue;
        }
        /* The idle level first: an active-low motor must not see a low pin. */
        gpio_direction_output(m[i].pin, ERM_IDLE(&m[i]));
        int shared = 0;
        for (int k = 0; k < i; k++) {
            shared |= m[k].ch == m[i].ch;
        }
        if (!shared) {                                   /* the channel and its timer, once */
            struct pwm_platform_data pd = {
                .frequency = 25000,
                .pwm_ch_num = m[i].ch,
                .pwm_timer_num = m[i].timer,
                .duty = 0,
                .pwm_aligned_mode = pwm_edge_aligned,
                .h_pin = (u8) -1,
                .l_pin = (u8) -1,
                .complementary_en = 0,
            };
            mcpwm_init(&pd);
        }
        PWM_CH_REG *reg = get_pwm_ch_reg(m[i].ch);
        reg->ch_con0 &= ~ERM_EN(&m[i]);                  /* detached: the GPIO level above */
        if (m[i].flags & ERM_ACTIVE_LOW) {
            reg->ch_con0 |= ERM_INV(&m[i]);
        } else {
            reg->ch_con0 &= ~ERM_INV(&m[i]);
        }
        gpio_direction_output(m[i].pin, ERM_IDLE(&m[i]));
    }
}

/* A motor that shares its channel: its own compare register, the shared
 * timer kept running (mcpwm_set_duty would stop it at 0 % or 100 %). */
static void erm_set_shared(int i, u16 duty)
{
    const struct erm_motor *m = &erm[i];
    PWM_CH_REG *reg = get_pwm_ch_reg(m->ch);
    PWM_TIMER_REG *tmr = get_pwm_timer_reg(m->timer);
    if (duty == 0) {
        reg->ch_con0 &= ~ERM_EN(m);                      /* detach: GPIO at the idle level */
        gpio_direction_output(m->pin, ERM_IDLE(m));
        return;
    }
    if (duty > 9999) {
        duty = 9999;
    }
    u32 cmp = tmr->tmr_pr * duty / 10000;
    if (m->flags & ERM_PIN_L) {
        reg->ch_cmpl = cmp;
    } else {
        reg->ch_cmph = cmp;
    }
    tmr->tmr_con |= 0b01;                                /* running (count up) */
    reg->ch_con0 |= ERM_EN(m);
}

static u16 erm_acc[ERM_MAX];            /* ERM_GPIO: the duty's running sum */

static void erm_set(int i, u16 duty)
{
    if (erm[i].flags & ERM_GPIO) {
        /* Pulses, not a level: the Nova's motors answer edges only (a
         * steady high did nothing, on/off at ~1 Hz was felt, 2026-12-16;
         * stock toggles them from a timer at 100-200 Hz). Each call is a
         * report tick (GP_TICK_MS = 3): on for one tick out of every n,
         * n 2 (~167 Hz, the strongest) .. 5 for weaker. */
        erm_duty[i] = duty;
        int on = 0;
        if (duty) {
            u16 n = duty >= 7000 ? 2 : duty >= 5000 ? 3 : duty >= 3000 ? 4 : 5;
            if (++erm_acc[i] >= n) {
                erm_acc[i] = 0;
            }
            on = erm_acc[i] == 0;
        } else {
            erm_acc[i] = 0;
        }
        gpio_write(erm[i].pin, on ? !ERM_IDLE(&erm[i]) : ERM_IDLE(&erm[i]));
        return;
    }
    if (duty == erm_duty[i]) {
        return;
    }
    erm_duty[i] = duty;
    if (erm[i].flags) {
        erm_set_shared(i, duty);
        return;
    }
    PWM_CH_REG *reg = get_pwm_ch_reg(erm[i].ch);
    if (duty == 0) {
        reg->ch_con0 &= ~BIT(2);                         /* detach: GPIO low */
    } else {
        mcpwm_set_duty(erm[i].ch, erm[i].timer, duty);
        reg->ch_con0 |= BIT(2);                          /* H_EN: PWM drives the pin */
    }
}

void erm_rumble_update(int i, u8 amp, u8 level, u16 dt_ms)
{
    if (i >= erm_n) {
        return;
    }
    if (erm[i].flags & ERM_EXT) {
        u8 a = level == 0 ? 0 : level >= ERM_LEVELS - 1 ? amp : (u32) amp * level / (ERM_LEVELS - 1);
        if (a != erm_duty[i]) {
            erm_duty[i] = a;
            erm_ext_set(i, a);
        }
        return;
    }
    const typeof(erm[0].lvl[0]) *l = &erm[i].lvl[level];
    u16 duty = 0;
    if (amp == 0 || l->max == 0) {
        erm_ms[i] = 0;
    } else if (erm_ms[i] <= l->kick_ms) {
        erm_ms[i] += dt_ms;
        duty = l->kick;
    } else {
        duty = l->min + (u32) amp * (l->max - l->min) / 255;
    }
    erm_set(i, duty);
}

__attribute__((weak)) void erm_ext_init(int i, const struct erm_motor *m)
{
}

__attribute__((weak)) void erm_ext_set(int i, u8 amp)
{
}

void erm_rumble_rekick(void)
{
    for (int i = 0; i < ERM_MAX; i++) {
        erm_ms[i] = 0;
    }
}
