/* hid:USER's accelerometer and gyroscope (motion.c) */
#ifndef PWR_MOTION_H
#define PWR_MOTION_H
#include "kernel.h"
#include "state.h"
void motion_bind(KObject *shared, KObject *accel_event, KObject *gyro_event);   /* hid:USER GetIPCHandles */
int motion_command(uint32_t *cmd);           /* hid:USER's 0x11 to 0x16; 1 when it was one */
void motion_update(double period);           /* each VBlank the game gets, period seconds after the last */
void motion_pad_gyro(const float v[3]);      /* the controller's, as SDL gives them (rad/s; m/s^2) */
void motion_pad_accel(const float v[3]);
void motion_pad_gone(void);
void motion_state_save(SBuf *b);
void motion_state_load(SRd *r);              /* NULL: the state has none */
#endif
