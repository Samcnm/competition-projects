#ifndef __DRV_VL53L1X_H__
#define __DRV_VL53L1X_H__

#include <stdint.h>

#define VL53L1X_ADDR_FRONT  0x30   /* 前方: 就座检测 */
#define VL53L1X_ADDR_LEFT   0x31   /* 左侧: 坐姿偏移 */
#define VL53L1X_ADDR_RIGHT  0x32   /* 右侧: 坐姿偏移 */
#define VL53L1X_ADDR_DOWN   0x33   /* 下方: 桌面高度 */

/* I2C 通信前必须调用: 关断所有 VL53L1X (拉低 XSHUT) */
void vl53l1x_xshut_early_init(void);

/* 初始化全部传感器 (4路 XSHUT 分时) */
int vl53l1x_init_all(void);

/* 电机干扰后恢复 (重初始化 I2C + 全部传感器) */
int vl53l1x_recover(void);

/* 单次测距, 返回 mm; <0 表示失败 */
int vl53l1x_read_mm(uint8_t addr);

/* 检查传感器是否在线 */
int vl53l1x_ping(uint8_t addr);

#endif
