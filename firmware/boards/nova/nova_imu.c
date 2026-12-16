/*
 * nova_imu.c: the Nova's motion sensor on a bit-banged IIC (SDA PC03, SCL
 * PC04, address 0x68), as stock (read_reg 0x1E0F3C2, write_reg 0x1E0F428).
 * Stock knows two parts by WHO_AM_I (0x75) and so does this:
 *   ICM-426xx (42605 0x42, 42686 0x44, 42688 0x47): stock writes bank 0,
 *     PWR_MGMT0 0x4E = 0x0F, GYRO_CONFIG0 0x4F, ACCEL_CONFIG0 0x50,
 *     GYRO_ACCEL_CONFIG0 0x52 = 0x11. Here: gyro +-2000 dps and accel +-4 g
 *     at 1 kHz (stock: 200 Hz), data 12 bytes big-endian from 0x1F.
 *   MPU-6500 family (0x70, 0x71, 0x68): PWR_MGMT_1 0x6B, gyro +-2000 dps,
 *     accel +-4 g, 1 kHz, data from 0x3B (accel, temp, gyro), big-endian.
 * Units out: SInput's, accel 8192 / g, gyro 16 / dps (the parts give 16.4).
 *
 * SCL is also R3's pin (the key pulls it to ground). Lines are driven both
 * ways, as stock does (fn 0x1E0F2xx: OUT set, DIR cleared for high): an
 * open-drain bus on the chip's pull-ups alone did not answer (2026-12-15,
 * WHO_AM_I read nothing). SCL goes back to an input with pull-up after
 * every transfer, so R3 reads normally in between; while R3 is down the
 * sensor isn't read (the last sample stays).
 */
#include "system/includes.h"
#include "app_config.h"

#ifdef CONFIG_BOARD_NOVA

#include "nova_pins.h"
#include "nova_imu.h"
#include "gamepad.h"
#include "gp_log.h"

#define SDA_BIT             BIT(NOVA_IMU_SDA - IO_PORTC_00)
#define SCL_BIT             BIT(NOVA_IMU_SCL - IO_PORTC_00)
#define IMU_ADDR            0x68

/* Half a bit: a few us at 96 MHz (~100 kHz; stock is slower still). */
u32 nova_imu_hb = 60;
static void hb(void)
{
    for (volatile u32 i = 0; i < nova_imu_hb; i++);
}
static inline void sda_lo(void)  { JL_PORTC->OUT &= ~SDA_BIT; JL_PORTC->DIR &= ~SDA_BIT; }
static inline void sda_rel(void) { JL_PORTC->OUT |= SDA_BIT; JL_PORTC->DIR &= ~SDA_BIT; }   /* driven high */
static inline void sda_input(void) { JL_PORTC->DIR |= SDA_BIT; }
static inline void scl_lo(void)  { JL_PORTC->OUT &= ~SCL_BIT; JL_PORTC->DIR &= ~SCL_BIT; }
static inline void scl_rel(void) { JL_PORTC->OUT |= SCL_BIT; JL_PORTC->DIR &= ~SCL_BIT; }   /* driven high */
static inline void bus_idle(void) { JL_PORTC->DIR |= SDA_BIT | SCL_BIT; }                  /* both inputs, pull-ups */
static inline int sda_in(void)   { return !!(JL_PORTC->IN & SDA_BIT); }

static void bus_init(void)
{
    JL_PORTC->OUT &= ~(SDA_BIT | SCL_BIT);      /* "driven" means low */
    JL_PORTC->PU |= SDA_BIT | SCL_BIT;
    JL_PORTC->PD &= ~(SDA_BIT | SCL_BIT);
    JL_PORTC->DIE |= SDA_BIT | SCL_BIT;
    JL_PORTC->DIR |= SDA_BIT | SCL_BIT;         /* idle: inputs on their pull-ups */
}

static void i2c_start(void)
{
    sda_rel(); scl_rel(); hb();
    sda_lo(); hb();
    scl_lo(); hb();
}

static void i2c_stop(void)
{
    sda_lo(); hb();
    scl_rel(); hb();
    sda_rel(); hb();
    bus_idle();
}

static int i2c_tx(u8 b)                         /* 1 = acked */
{
    for (int i = 7; i >= 0; i--) {
        if (b & BIT(i)) {
            sda_rel();
        } else {
            sda_lo();
        }
        hb(); scl_rel(); hb(); scl_lo();
    }
    sda_input(); hb(); scl_rel(); hb();
    int ack = !sda_in();
    scl_lo(); hb();
    return ack;
}

static u8 i2c_rx(int ack)
{
    u8 b = 0;
    sda_input();
    for (int i = 7; i >= 0; i--) {
        hb(); scl_rel(); hb();
        b = (b << 1) | sda_in();
        scl_lo();
    }
    if (ack) {
        sda_lo();
    } else {
        sda_rel();
    }
    hb(); scl_rel(); hb(); scl_lo();
    return b;
}

static int imu_write(u8 reg, u8 val)
{
    i2c_start();
    int ok = i2c_tx(IMU_ADDR << 1) && i2c_tx(reg) && i2c_tx(val);
    i2c_stop();
    return ok;
}

static int imu_read(u8 reg, u8 *buf, int n)
{
    i2c_start();
    int ok = i2c_tx(IMU_ADDR << 1) && i2c_tx(reg);
    if (ok) {
        i2c_start();                            /* repeated start */
        ok = i2c_tx((IMU_ADDR << 1) | 1);
        for (int i = 0; ok && i < n; i++) {
            buf[i] = i2c_rx(i < n - 1);
        }
    }
    i2c_stop();
    return ok;
}

static int r3_down(void)
{
    return !(JL_PORTC->IN & SCL_BIT);
}

enum { IMU_OFF, IMU_RESET, IMU_RUN, IMU_ABSENT };
static u8 imu_state, imu_kind, imu_who;         /* kind: 1 ICM-426xx, 2 MPU-6500 */
static u32 imu_t0;
u32 nova_imu_reads, nova_imu_fails;
s16 nova_imu_raw[6];                            /* last sample as the part gives it: accel XYZ, gyro XYZ */

void nova_imu_init(void)
{
    bus_init();
    for (volatile int i = 0; i < 200000; i++);  /* a few ms: the part's own start-up */
    u8 who = 0;
    for (int tries = 0; tries < 3 && !imu_read(0x75, &who, 1); tries++) {
        i2c_stop();
    }
    imu_who = who;
    if (who == 0xBD || who == 0x42 || who == 0x44 || who == 0x47) {   /* 0xBD: the one stock checks for */
        imu_kind = 1;
        imu_write(0x76, 0x00);                  /* bank 0 */
        imu_write(0x11, 0x01);                  /* DEVICE_CONFIG: soft reset (1 ms) */
    } else if (who != 0x00 && who != 0xFF) {             /* stock: anything else is the MPU-6500 path */
        imu_kind = 2;
        imu_write(0x6B, 0x80);                  /* PWR_MGMT_1: reset (100 ms) */
    } else {
        imu_state = IMU_ABSENT;
        gp_log("imu: none (WHO_AM_I %02x)", who);
        return;
    }
    imu_t0 = gp_ms();
    imu_state = IMU_RESET;
    gp_log("imu: WHO_AM_I %02x (%s)", who, imu_kind == 1 ? "ICM-426xx" : "MPU-6500");
}

static void imu_configure(void)
{
    if (imu_kind == 1) {
        imu_write(0x76, 0x00);
        imu_write(0x4E, 0x0F);                  /* PWR_MGMT0: gyro + accel low-noise mode */
        for (volatile int i = 0; i < 30000; i++);   /* 200 us before the next write */
        imu_write(0x4F, 0x06);                  /* GYRO_CONFIG0: +-2000 dps, 1 kHz */
        imu_write(0x50, 0x46);                  /* ACCEL_CONFIG0: +-4 g, 1 kHz */
        imu_write(0x52, 0x11);                  /* GYRO_ACCEL_CONFIG0: stock's filter bandwidth */
    } else {
        imu_write(0x6B, 0x01);                  /* clock from the gyro PLL */
        imu_write(0x19, 0x00);                  /* SMPLRT_DIV: 1 kHz */
        imu_write(0x1A, 0x01);                  /* CONFIG: gyro DLPF 184 Hz */
        imu_write(0x1B, 0x18);                  /* GYRO_CONFIG: +-2000 dps */
        imu_write(0x1C, 0x08);                  /* ACCEL_CONFIG: +-4 g */
        imu_write(0x1D, 0x01);                  /* ACCEL_CONFIG2: DLPF 184 Hz */
    }
}

static s16 be16(const u8 *p)
{
    return (s16)((p[0] << 8) | p[1]);
}

/* 16.4 LSB/dps to SInput's 16. */
static s16 gyro_scale(s16 v)
{
    return (s16)((s32)v * 125 / 128);
}

/* Report tick. 1 with a new sample in r (accel XYZ, gyro XYZ in SInput's units, the part's axes). */
int nova_imu_poll(s16 r[6])
{
    if (imu_state == IMU_RESET) {
        if (gp_ms() - imu_t0 < (imu_kind == 1 ? 5 : 120)) {
            return 0;
        }
        if (r3_down()) {
            return 0;
        }
        imu_configure();
        imu_state = IMU_RUN;
        return 0;
    }
    if (imu_state != IMU_RUN || r3_down()) {
        return 0;
    }
    u8 d[14];
    int ok = imu_kind == 1 ? imu_read(0x1F, d, 12) : imu_read(0x3B, d, 14);
    nova_imu_reads++;
    if (!ok || r3_down()) {                     /* R3 pressed mid-transfer: the bytes can't be trusted */
        nova_imu_fails++;
        return 0;
    }
    const u8 *g = imu_kind == 1 ? d + 6 : d + 8;
    for (int i = 0; i < 3; i++) {
        nova_imu_raw[i] = be16(d + 2 * i);
        nova_imu_raw[3 + i] = be16(g + 2 * i);
        r[i] = nova_imu_raw[i];
        r[3 + i] = gyro_scale(nova_imu_raw[3 + i]);
    }
    return 1;
}

int nova_imu_read_reg(u8 reg, u8 *v)
{
    bus_init();
    return imu_read(reg, v, 1);
}

u8 nova_imu_who(void)
{
    return imu_state == IMU_ABSENT ? 0 : imu_who;
}

#endif
