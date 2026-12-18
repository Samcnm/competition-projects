#ifndef __DRV_WS2812_H__
#define __DRV_WS2812_H__

#include <stdint.h>

#define WS2812_LED_COUNT  8   /* 灯珠数量 */

/* 初始化 */
void ws2812_init(void);

/* 设置全部灯珠为同一颜色 */
void ws2812_set_all(uint8_t r, uint8_t g, uint8_t b);

/* 坐姿状态更新: 0=无人, 1=正常, 2=偏左, 3=偏右, 4=久坐提醒 */
void ws2812_posture_update(int state);

#endif
