#ifndef __K230D_COMM_H__
#define __K230D_COMM_H__

#include <stdint.h>
#include <stdbool.h>

/* K230D 命令码（0xA0 范围，避免与 IoT 命令 0x01~0x06 冲突） */
#define K230D_CMD_LIGHT_ON    0xA0
#define K230D_CMD_LIGHT_OFF   0xA1
#define K230D_CMD_LIFT_UP     0xA2
#define K230D_CMD_LIFT_DOWN   0xA3
#define K230D_CMD_LIFT_STOP   0xA4
#define K230D_CMD_GET_SENSORS 0xA5

void k230d_comm_init(void);
void k230d_send_sensor_data(double temp, double humi, double lum);

#endif
