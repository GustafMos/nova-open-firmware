/*
 * erm_rumble.h: ERM rumble motors on MCPWM hardware pins, 25 kHz, driven as
 * stock GameSir firmware does (C2 0x1E68CF6..0x1E68E82): an intensity level
 * 0..ERM_LEVELS-1 picks per motor a duty range min..max and a start "kick".
 * When a motor starts it is driven at the kick duty for the kick time, then
 * at min + amp * (max - min) / 255; amplitude 0 stops it and re-arms the
 * kick. Level 0 is off. Duty in 1/10000.
 *
 * Off is the pin as a plain GPIO driven to its idle level, not a 0 % PWM:
 * the PWM output is detached (H_EN / L_EN off) so a stopped timer can't
 * leave the pin on.
 *
 * flags (0 on the C2): ERM_PIN_L, the pin is the channel's L output (two
 * motors may share one channel, H and L, each with its own compare
 * register: the T4n); ERM_ACTIVE_LOW, the motor runs while the pin is low
 * (idle high, the PWM output inverted).
 */
#ifndef ERM_RUMBLE_H
#define ERM_RUMBLE_H

#include "typedef.h"
#include "asm/mcpwm.h"

#define ERM_LEVELS          5

struct erm_motor {
    u8 pin;
    pwm_ch_num_type ch;
    pwm_timer_num_type timer;
    struct { u16 kick, kick_ms, min, max; } lvl[ERM_LEVELS];
    u8 flags;                           /* ERM_PIN_L | ERM_ACTIVE_LOW */
};
#define ERM_PIN_L           0x01
#define ERM_ACTIVE_LOW      0x02
#define ERM_GPIO            0x04        /* no MCPWM: the pin as a GPIO, the duty spread over the
                                         * report ticks (the Nova: its MCPWM outputs never moved
                                         * the motors, a plain high did, 2026-12-16; stock drives
                                         * them from a timer by GPIO too) */
#define ERM_EXT             0x08        /* the board drives it: erm_ext_init / erm_ext_set (the Nova:
                                         * stock's 250 kHz MCPWM + timer waveform, 2026-12-16) */

void erm_rumble_init(const struct erm_motor *m, int n);
/* Every report tick (dt_ms since the last call). */
void erm_rumble_update(int i, u8 amp, u8 level, u16 dt_ms);
void erm_rumble_rekick(void);           /* start every running motor with its kick again */

/* ERM_EXT motors: the board's (weak no-op defaults in erm_rumble.c). amp
 * 0..255 already scaled by the owner's level; 0 = off. Poll / tick context. */
void erm_ext_init(int i, const struct erm_motor *m);
void erm_ext_set(int i, u8 amp);

#endif
