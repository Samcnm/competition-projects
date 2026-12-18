#ifndef BSP_SERVO_H
#define BSP_SERVO_H

#include "zf_common_headfile.h"

#define SERVO_PULSE_MIN_US  (500U)
#define SERVO_PULSE_MAX_US  (2500U)
#define SERVO_PULSE_CENTER_US (1500U)

void servo_init(void);
void servo_set_pulse_us(uint16 pulse_us);
void servo_center(void);

#endif
