#ifndef __DRV_BEEP_H__
#define __DRV_BEEP_H__

#include "stdbool.h"

void beep_dev_init(void);
void beep_alarm_on(void);
void beep_alarm_off(void);
bool get_beep_state(void);

#endif
