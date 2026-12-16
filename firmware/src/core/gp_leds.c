/* gp_leds.c: see gp_leds.h. */
#include "system/includes.h"
#include "gp_leds.h"
#include "gp_settings.h"

u8 gp_led_rgb[GP_LEDS_MAX][3];

static u8 gp_player;                    /* 0 = unassigned, 1..4 */
static u8 gp_host_rgb[3] = {16, 16, 16};
static u8 gp_host_set;                  /* the host sent a colour (SInput 0x04): it wins until the owner changes theirs */
static u8 gp_owner_rgb[3];              /* the owner's light now (gp_leds_animate) */
static u8 gp_per_led[GP_LEDS_MAX][3];
enum { PER_LED_OFF, PER_LED_BUT_PLAYERS, PER_LED_ALL };   /* the host's per-LED colours cover ... */
static u8 gp_per_led_on;
static u8 gp_link_rgb[3] = {0, 0, 16};  /* lit player LEDs: the link (Bluetooth blue, USB white, receiver purple) */
#define PROFILE_SHOW_MS     1000
static volatile u8 gp_prof_on;
static volatile u32 gp_prof_t0;         /* showing the profile number (purple, the profile's LED) */
static u8 gp_searching;                 /* receiver link, not connected: all player LEDs purple */
static const u8 gp_receiver_rgb[3] = {10, 0, 16};

/* Low battery: Home flashes red, LOWBAT_ON_MS every LOWBAT_PERIOD_MS, over
 * whatever it shows otherwise (the host's colour, or the breathing). */
#define LOWBAT_PERIOD_MS    2000
#define LOWBAT_ON_MS        300
static u8 gp_lowbat_rgb[3] = {40, 0, 0};
static u8 gp_lowbat, gp_lowbat_lit;
static u32 gp_lowbat_t0;               /* gp_ms() when low started: the flash's phase */

/* Powering off: dark until charging takes the LEDs (gp_leds_release). The
 * host's LED commands still came while Home was held and the link closed,
 * and lit the LEDs again for a moment between dark and off. */
static volatile u8 gp_leds_held;

void gp_leds_send(void)
{
    if (gp_leds_held) {
        return;
    }
    gp_board_led_send((const u8 (*)[3])gp_led_rgb, gp_board_info.leds.count);
}

void gp_leds_dark(void)
{
    memset(gp_led_rgb, 0, sizeof(gp_led_rgb));
    gp_board_led_send((const u8 (*)[3])gp_led_rgb, gp_board_info.leds.count);   /* held or not */
}

void gp_leds_hold_dark(void)
{
    gp_leds_held = 1;
    gp_leds_dark();
}

void gp_leds_release(void)
{
    gp_leds_held = 0;
}

/* Player LED k (0..3) lit for player numbers above k; -1 if the slot isn't one. */
static int player_index(int slot)
{
    for (int k = 0; k < 4; k++) {
        if (gp_board_info.leds.player[k] == slot) {
            return k;
        }
    }
    return -1;
}

/* The player LEDs show the player number in the link's colour; with no
 * number from the host (Windows over Bluetooth never sends one) player 1,
 * so the link always shows. */
void gp_leds_update(void)
{
    static const u8 off[3] = {0, 0, 0}, prof_rgb[3] = {12, 0, 16};
    u8 player = gp_player ? gp_player : 1;
    for (int i = 0; i < gp_board_info.leds.count; i++) {
        int k = player_index(i);
        const u8 *c = gp_host_set ? gp_host_rgb : gp_owner_rgb;
        if (k >= 0) {
            c = (k < player) ? gp_link_rgb : off;
        }
        if (gp_per_led_on == PER_LED_ALL || (gp_per_led_on == PER_LED_BUT_PLAYERS && k < 0)) {
            c = gp_per_led[i];
        }
        if (k >= 0 && gp_searching) {
            c = gp_receiver_rgb;                         /* receiver link, not connected */
        }
        if (k >= 0 && gp_prof_on) {
            c = k == gp_settings.profile ? prof_rgb : off;   /* the profile number, for a moment */
        }
        if (i == gp_board_info.leds.home && gp_lowbat_lit) {
            c = gp_lowbat_rgb;
        }
        memcpy(gp_led_rgb[i], c, 3);
    }
    gp_leds_send();
}

void gp_leds_low_battery(int low, int connected)
{
    u8 lit = 0;
    if (low) {
        if (!gp_lowbat) {
            gp_lowbat_t0 = gp_ms();
        }
        lit = (gp_ms() - gp_lowbat_t0) % LOWBAT_PERIOD_MS < LOWBAT_ON_MS;
    }
    gp_lowbat = low;
    if (lit != gp_lowbat_lit) {
        gp_lowbat_lit = lit;
        if (connected) {
            gp_leds_update();                            /* not connected: gp_leds_home_anim draws it */
        }
    }
}

void gp_leds_set_lowbat_rgb(const u8 *rgb)
{
    memcpy(gp_lowbat_rgb, rgb, 3);
}

void gp_leds_set_searching(int on)
{
    if (on != gp_searching) {
        gp_searching = on;
        gp_leds_update();
    }
}

void gp_leds_show_profile(void)
{
    gp_prof_t0 = gp_ms();                                /* before the flag: the poll reads the flag first */
    gp_prof_on = 1;
    gp_leds_update();
}

void gp_leds_poll(void)
{
    if (gp_prof_on && gp_ms() - gp_prof_t0 >= PROFILE_SHOW_MS) {
        gp_prof_on = 0;
        gp_leds_update();                                /* back to the player number */
    }
}

void gp_leds_set_link(int link)
{
    static const u8 rgb[3][3] = {
        {0, 0, 16},                                      /* GP_LEDS_LINK_BT: blue */
        {16, 16, 16},                                    /* GP_LEDS_LINK_USB: white */
        {10, 0, 16},                                     /* GP_LEDS_LINK_RECEIVER: purple (gp_receiver_rgb) */
    };
    memcpy(gp_link_rgb, rgb[link < 3 ? link : 0], 3);
    gp_leds_update();
}

void gp_leds_set_player(u8 player)
{
    gp_player = player;
    gp_leds_update();
}

/* A host's colours at the owner's brightness (led_brightness): Steam sets
 * full-power colours, blinding on a desk (2026-12-16, the Nova). */
static void gp_leds_dim(u8 *dst, const u8 *src, int n)
{
    for (int k = 0; k < n; k++) {
        dst[k] = src[k] * gp_settings.led_brightness / 100;
    }
}

void gp_leds_set_host_rgb(const u8 *rgb)
{
    gp_leds_dim(gp_host_rgb, rgb, 3);
    gp_host_set = 1;
    gp_per_led_on = PER_LED_OFF;
    gp_leds_update();
}

void gp_leds_set_per_led(const u8 *rgb8, u8 incl_players)
{
    gp_leds_dim(&gp_per_led[0][0], rgb8, 8 * 3);        /* SInput 0x80 carries 8 slots */
    gp_per_led_on = incl_players ? PER_LED_ALL : PER_LED_BUT_PLAYERS;
    gp_leds_update();
}

/* The owner's light (settings led_*): Home and the other non-player LEDs,
 * steady, breathing or cycling through the rainbow, at led_brightness. A
 * change of any of them takes over from the host's colour and per-LED
 * commands again. Sent at most every ANIM_MS, and only when the colour moved. */
#define ANIM_MS             30
#define OWNER_BREATH_MS     4000
#define RAINBOW_MS          6000

static void hue_rgb(u32 h, u8 *out)                      /* h 0..1535: six 256-step ramps */
{
    u32 s = h >> 8, f = h & 255;
    u8 up = f, dn = 255 - f;
    const u8 tab[6][3] = { {255, up, 0}, {dn, 255, 0}, {0, 255, up}, {0, dn, 255}, {up, 0, 255}, {255, 0, dn} };
    memcpy(out, tab[s % 6], 3);
}

void gp_leds_animate(void)
{
    static u8 last[5];
    static u32 t_last;
    u8 cur[5] = { gp_settings.led_r, gp_settings.led_g, gp_settings.led_b,
                  gp_settings.led_brightness, gp_settings.led_effect };
    if (memcmp(cur, last, sizeof(cur))) {
        if (last[3] || last[4] || last[0] || last[1] || last[2]) {
            gp_host_set = 0;                             /* the owner changed it (not the first call): theirs again */
            gp_per_led_on = PER_LED_OFF;
        }
        memcpy(last, cur, sizeof(cur));
        t_last = gp_ms() - ANIM_MS;                      /* now */
    } else if (gp_settings.led_effect == GP_LED_STEADY || gp_settings.led_effect == GP_LED_OFF) {
        return;                                          /* nothing moves */
    }
    u32 now = gp_ms();
    if (now - t_last < ANIM_MS) {
        return;
    }
    t_last = now;
    u8 rgb[3] = { gp_settings.led_r, gp_settings.led_g, gp_settings.led_b };
    u32 level = gp_settings.led_brightness * 256 / 100;  /* 0..256 */
    switch (gp_settings.led_effect) {
    case GP_LED_BREATHING: {
        u32 t = now % OWNER_BREATH_MS, half = OWNER_BREATH_MS / 2;
        u32 x = t < half ? t : OWNER_BREATH_MS - t;      /* 0 .. half */
        level = level * (16 + 240 * x / half * x / half) / 256;   /* squared, never quite dark */
        break;
    }
    case GP_LED_RAINBOW:
        hue_rgb((now % RAINBOW_MS) * 1536 / RAINBOW_MS, rgb);
        break;
    case GP_LED_OFF:
        level = 0;
        break;
    default:
        break;
    }
    u8 out[3];
    for (int k = 0; k < 3; k++) {
        out[k] = rgb[k] * level / 256;
    }
    if (memcmp(out, gp_owner_rgb, 3)) {
        memcpy(gp_owner_rgb, out, 3);
        if (!gp_host_set) {
            gp_leds_update();
        }
    }
}

/* Home LED while no host is connected, as stock: it breathes slowly while
 * reconnecting / waiting and flashes in pairing mode, in the colour of the
 * input mode (gp_core.c: Steam yellow, Xbox green, DS4 blue, Switch red). Only the Home slot changes; the host's LED
 * commands only come while connected, so the two never send at once. */
#define HOME_PEAK           48              /* brightness at the top of a breath / a flash */
#define BREATH_MS           3000            /* one breath, in and out */
#define FLASH_MS            400             /* one flash period (on half, off half) */
static u8 gp_mode_rgb[3] = { 16, 16, 16 };  /* the input mode's colour (set at start: gp_core.c), 16 = full */

void gp_leds_set_mode_colour(const u8 *rgb)
{
    memcpy(gp_mode_rgb, rgb, 3);
    memcpy(gp_host_rgb, rgb, 3);                         /* also the colour until a host sets one */
}

void gp_leds_home_anim(int pairing)
{
    u32 level, t;
    if (pairing) {
        t = gp_ms() % FLASH_MS;                          /* the phase by the clock */
        level = t < FLASH_MS / 2 ? HOME_PEAK : 0;
    } else {
        t = gp_ms() % BREATH_MS;
        u32 x = t < BREATH_MS / 2 ? t : BREATH_MS - t;  /* 0 .. half, triangle */
        level = HOME_PEAK * x * x / ((BREATH_MS / 2) * (BREATH_MS / 2));   /* squared: looks even */
    }
    for (int k = 0; k < 3; k++) {
        gp_led_rgb[gp_board_info.leds.home][k] = gp_lowbat_lit ? gp_lowbat_rgb[k] : gp_mode_rgb[k] * level / 16;
    }
    gp_leds_send();
}
