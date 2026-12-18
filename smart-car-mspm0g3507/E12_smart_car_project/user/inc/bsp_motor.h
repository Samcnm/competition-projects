#ifndef BSP_MOTOR_H
#define BSP_MOTOR_H

#include "zf_common_headfile.h"

#define MOTOR_SPEED_MAX (10000)

void motor_init(void);
void motor_left_set(int16 speed);
void motor_right_set(int16 speed);
void motor_stop(void);

#endif
