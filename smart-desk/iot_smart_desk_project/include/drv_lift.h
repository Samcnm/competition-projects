#ifndef __DRV_LIFT_H__
#define __DRV_LIFT_H__

#include  "stdbool.h"

typedef enum {
    LIFT_STOP = 0,
    LIFT_RISE,
    LIFT_DOWN
} lift_state_t;

void lift_dev_init(void);
void lift_set_state(lift_state_t state);
lift_state_t get_lift_state(void);

#endif