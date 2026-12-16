/* nova_imu.h: the Nova's motion sensor (nova_imu.c). */
#ifndef NOVA_IMU_H
#define NOVA_IMU_H

#include "typedef.h"

void nova_imu_init(void);                       /* gp_board_start: probe, reset */
int  nova_imu_poll(s16 r[6]);                   /* report tick: 1 = new sample (accel, gyro; SInput units, part's axes) */
u8   nova_imu_who(void);
int  nova_imu_read_reg(u8 reg, u8 *v);           /* debug: 1 = acked */                        /* WHO_AM_I, 0 if none */
extern u32 nova_imu_reads, nova_imu_fails;
extern s16 nova_imu_raw[6];
extern u32 nova_imu_hb;                         /* half-bit delay (debug: "imuhb N") */

#endif
