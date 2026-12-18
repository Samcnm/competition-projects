#ifndef HAL_BSP_MPU6050_H
#define HAL_BSP_MPU6050_H

#include <stdint.h>
#include "errcode.h"

/*
 * WEAR 板 U2 = MPU6050（六轴：三轴加速度 + 三轴陀螺仪），I2C 从机。
 * ADO 地址脚在 WEAR 板上是飞出去的，没有上下拉，跳不跳线决定 0x68 还是 0x69，
 * 所以 init 时两个都试，用 WHO_AM_I 定案，不要把地址写死。
 */
#define MPU6050_I2C_ADDR_ADO_LOW   0x68
#define MPU6050_I2C_ADDR_ADO_HIGH  0x69

/* 寄存器，地址见 MPU-6000/MPU-6050 Register Map */
#define MPU6050_REG_SMPLRT_DIV     0x19
#define MPU6050_REG_CONFIG         0x1A
#define MPU6050_REG_GYRO_CONFIG    0x1B
#define MPU6050_REG_ACCEL_CONFIG   0x1C
#define MPU6050_REG_ACCEL_XOUT_H   0x3B
#define MPU6050_REG_GYRO_XOUT_H    0x43
#define MPU6050_REG_PWR_MGMT_1     0x6B
#define MPU6050_REG_WHO_AM_I       0x75

/* WHO_AM_I 的合法值。I2C 地址高 6 位是 0x68，低 1 位留给了 ADO，
 * 所以 0x68 和 0x69 读回来的都是 0x68——不能拿它反推 ADO 接了什么。 */
#define MPU6050_WHO_AM_I_VALUE     0x68

/* ACCEL_CONFIG = 0x01 -> ±2g，灵敏度 16384 LSB/g */
#define MPU6050_ACCEL_FS_2G        0x01
#define MPU6050_ACCEL_SCALE_2G     16384

/* 1g 折算成 mg，用来算"去重力后的合加速度幅值" */
#define MPU6050_ONE_G_MG           1000

/*
 * 采样窗口：每个本地周期连采 8 次、间隔 10ms，窗口约 80ms。
 * 取 8 次是因为敲门/冲击持续几十毫秒，采样点太疏会正好漏在间隙里；
 * 取 80ms 而不是更长，是因为这段是阻塞在主循环里的，再长会挤掉一个循环节拍。
 */
#define BHM_MPU_BURST_N            8
#define BHM_MPU_BURST_GAP_MS       10

typedef struct {
    int16_t acc_x;
    int16_t acc_y;
    int16_t acc_z;
    int16_t gyro_x;
    int16_t gyro_y;
    int16_t gyro_z;
} mpu6050_raw_t;

typedef struct {
    int16_t  pitch;    /* 去皮后 = 相对基准的倾斜角 0..18000；未去皮 = 俯仰角 -9000..+9000 */
    int16_t  roll;     /* 横滚角，0.01 度；去皮后恒 0（告警只看倾斜大小，不看偏向哪边） */
    uint16_t vib_mg;   /* 去重力后的合加速度幅值，mg，静止约 0 */
} mpu6050_motion_t;

/*
 * 初始化并锁定 I2C 地址。bus 由调用方给（节点3 用 bus1，和 AHT20/OLED 同一条）。
 * 返回 ERRCODE_SUCC 表示在某个地址上认到了 WHO_AM_I；失败时 g_addr 无效，
 * 后续 read 会直接返回 ERRCODE_FAIL，不会往总线上乱发。
 */
errcode_t mpu6050_init(uint8_t bus);

/* 读一次六轴原始值。失败时 *raw 保持调用方的初值不变 */
errcode_t mpu6050_read_raw(mpu6050_raw_t *raw);

/*
 * 读一次六轴并算出运动量（倾角 + 振动峰值）。内部连采 BHM_MPU_BURST_N 次，
 * 见 .c 里的说明——单个采样点抓不住几十毫秒的冲击，必须开窗口取峰值。
 * 失败时 *out 保持调用方的初值不变。
 */
errcode_t mpu6050_read_motion(mpu6050_motion_t *out);

/* 原始值 -> 倾角 + 去重力幅值。纯整数运算，不碰硬件 */
void mpu6050_calc_motion(const mpu6050_raw_t *raw, mpu6050_motion_t *out);

/*
 * 去皮（归零）：把"当前这个姿态"记成零倾斜基准，之后 calc_motion 输出的
 * pitch/roll 都变成"相对基准转过了多少度"，不再是相对芯片自身坐标轴的绝对倾角。
 *
 * 为什么必须做：模块是粘在房屋模型顶上的，粘的角度不可能正好水平，桌面和房屋
 * 底座本身也不水平。绝对倾角把这三项误差一起吃进去——2026-11-06 实测房屋水平
 * 摆放时稳定读 0.9°，正好落在倾角通道 L1 的滞环死区（释放 0.4°、触发 1.0°）里，
 * FSM 既不升也降不了，永久锁档，蜂鸣器响个不停。去皮之后参考姿态恒读 0.00°，
 * 死区不再被命中，阈值才是真正的"结构倾斜量"。
 *
 * 基准怎么建：把当前重力向量归一化后存下来（Q12）。之后每次读数都算它和基准的
 * 夹角 atan2(|g x g0|, g . g0)，结果写进 pitch，roll 恒 0。夹角恒在 0..180°，
 * 房屋倒下这种大转角自动正确，OLED 和遥测上显示的数也对得上"倒了多少度"。
 *
 * 不能改成 pitch/roll 直接相减，也不能换成基准坐标系下的两轴分量：模块转过
 * 90° 以后 az 变负，atan2(±, az) 会绕过 ±90° 继续涨。2026-11-06 实测房屋从
 * 水平放到倒下，真实夹角 95°，而两轴分量的 max(|pitch|,|roll|) 算出 163°，
 * 分量相减更是算出 188°。必须走三维向量的夹角。
 */
void mpu6050_tare_set(void);
uint8_t mpu6050_tared(void);

/* init 定下来的从机地址，0 表示还没初始化成功，仅用于打印日志 */
uint8_t mpu6050_addr(void);

#endif /* HAL_BSP_MPU6050_H */
