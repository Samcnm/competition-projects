#ifndef BSP_ENCODER_H
#define BSP_ENCODER_H

#include "zf_common_headfile.h"

/* Exposed for the Keil Watch window during hardware testing. */
extern volatile int32 encoder_left_count;
extern volatile int32 encoder_right_count;
extern volatile uint8 encoder_left_a_level;
extern volatile uint8 encoder_left_b_level;
extern volatile uint8 encoder_right_a_level;
extern volatile uint8 encoder_right_b_level;

void encoder_init(void);
void encoder_update(void);
void encoder_sample_and_print(void);

#endif
