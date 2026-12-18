#ifndef __DRV_FAN_H__
#define __DRV_FAN_H__

#include "stdbool.h"

void fan_dev_init(void);
void fan_set_state(bool state);
bool get_fan_state(void);

#endif
