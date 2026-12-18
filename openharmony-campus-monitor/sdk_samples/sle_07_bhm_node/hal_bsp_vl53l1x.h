#ifndef HAL_BSP_VL53L1X_H
#define HAL_BSP_VL53L1X_H

#include <stdint.h>

/* 两条总线都能用，但 WS63 只有 I2C1 的引脚是文档化的：GPIO_16(SCL)/GPIO_15(SDA) */
#define VL53L1X_I2C_IDX      1
#define VL53L1X_I2C_ADDR     0x29   /* 出厂默认 7 位地址，两颗模块上电都是这个 */

/* 编址之后的两个地址。第一颗改到 0x30，第二颗留在 0x29 */
#define VL53L1X_ADDR_A       0x30
#define VL53L1X_ADDR_B       0x29

/*
 * 单颗初始化：不碰 XSHUT，直接用 addr 上已有的这颗（默认 0x29）。
 * 只挂一颗、XSHUT 没接时用这个；vl53l1x_init2() 的两个 xshut 参数都传 0xFF
 * 会一颗都不初始化。前提是 I2C 总线已由调用方拉起。返回 0 成功。
 */
int vl53l1x_init_one(uint8_t addr);

/*
 * 上电时序：两颗都先按住 XSHUT，再逐颗放开、编址。
 * 两颗模块默认同址，若同时放开总线上就有两个 0x29，谁发的都分不清。
 * xshut_a / xshut_b 是 XSHUT 脚接的 GPIO 号；某个脚没接就传 0xFF，该颗跳过。
 * 返回成功初始化的颗数。
 */
int vl53l1x_init2(uint8_t xshut_a, uint8_t xshut_b);

/* 读模型 ID(寄存器 0x010F)，VL53L1X 恒为 0xEACC。地址写错/没上电都会失败 */
int vl53l1x_ping(uint8_t addr);

/* 读一次距离，单位 mm。返回 0 成功，负值失败 */
int vl53l1x_read_mm(uint8_t addr, uint16_t *mm);

/* 读 0x0089 RESULT__RANGE_STATUS，0 才是有效测距。
 * 距离读到 0 时分不清"没测到"和"根本没在测距"，这个寄存器能分开 */
int vl53l1x_read_status(uint8_t addr, uint8_t *status);

/* 读 0x0087 SYSTEM_MODE_START：0x40 = 正在连续测距，0x00 = 停着。
 * 结果寄存器从来没被写过（status 恒 0x00）时，用这个确认是不是根本没起测 */
int vl53l1x_read_mode(uint8_t addr, uint8_t *mode);

/*
 * 读峰值信号率，kcps。距离读到 0 时先看这个数，能分开三种完全不同的故障：
 *   ~0    -> 光路不通（窗口被挡 / 目标不在 FOV / 激光没出）
 *   正常  -> 光路通，问题在校准或阈值
 *   很大  -> 目标贴镜头，近场饱和
 */
int vl53l1x_read_signal_kcps(uint8_t addr, uint16_t *kcps);

/* 单独发一次 RANGE_START。mode 读回 0x00 时用它拉起来 */
int vl53l1x_start(uint8_t addr);

/* 列出总线上所有会应答的地址。两颗只上线一颗时，一眼看出是不是地址撞车 */
void vl53l1x_scan(void);

#endif
