#ifndef BSP_GRAY_H
#define BSP_GRAY_H

#include "zf_common_headfile.h"

#define GRAY_SENSOR_COUNT (8)

extern volatile uint8 gray_raw[8];
extern volatile uint8 gray_i2c_status;
extern volatile uint8 gray_i2c_online;
extern volatile uint8 gray_i2c_ack_mask;
extern volatile uint8 gray_i2c_detected_address;
extern volatile uint8 gray_line_active_count;
extern volatile int16 gray_line_error;

void gray_init(void);
void gray_read(void);
int16 gray_get_line_error(void);
void gray_sample_and_print(void);

#endif
