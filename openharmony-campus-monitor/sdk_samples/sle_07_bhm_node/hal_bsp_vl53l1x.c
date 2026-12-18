/*
 * Copyright (c) 2024 Beijing HuaQingYuanJian Education Technology Co., Ltd.
 * Licensed under the Apache License, Version 2.0 (the "License");
 * you may not use this file except in compliance with the License.
 * You may obtain a copy of the License at
 *
 *     http://www.apache.org/licenses/LICENSE-2.0
 *
 * Unless required by applicable law or agreed to in writing, software
 * distributed under the License is distributed on an "AS IS" BASIS,
 * WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
 * See the License for the specific language governing permissions and
 * limitations under the License.
 */

/*
 * VL53L1X ToF 测距，移植自 Smart_desk 项目的 drv_vl53l1x.c。
 * 寄存器序列照抄 ST SW-IMG009 v3.5.5 "simple API"，没有重新设计，
 * 只把底层换掉：LzI2cWrite/LzI2cReadReg -> uapi_i2c_master_write / writeread，
 * LOS_Msleep -> osal_msleep，xshut_set -> uapi_gpio_set_val。
 *
 * 关键点：VL53L1X 的寄存器是 16 位地址，读寄存器必须"写 2 字节地址 -> 紧接着读"
 * 且中间不能有 STOP。SDK 的 uapi_i2c_master_write() 把 stop_flag 写死成 true，
 * 单用它写指针是无效的；uapi_i2c_master_writeread() 已修成真正的 restart 读，
 * 所以这里所有读都走它。
 */

#include "hal_bsp_vl53l1x.h"
#include "stdio.h"
#include "pinctrl.h"
#include "gpio.h"
#include "i2c.h"
#include "soc_osal.h"
#include "errcode.h"

/* 节点样例里 I2C1 引脚复用统一是 mode 2 */
#define VL53L1X_SCL_PIN  16
#define VL53L1X_SDA_PIN  15
#define VL53L1X_PIN_MODE 2

/* 两颗一起挂时 400kHz 会在读 0x0031 上 ACK 错（0x80001314），
 * 降到 VL53L1X 手册保证的 100kHz。每循环多读两帧也来得及。 */
#define VL53L1X_I2C_SPEED 100000

/*
 * 0x2D..0x87 共 91 字节的出厂推荐配置，来自 ST SW-IMG009 的 default_configuration。
 * 一字都别改。
 */
static const uint8_t VL53_CONFIG[] = {
    0x00, 0x00, 0x00, 0x01, 0x02, 0x00, 0x02, 0x08, 0x00, 0x08, 0x10, 0x01, 0x01, 0x00, 0x00, 0x00,
    0x00, 0xff, 0x00, 0x0F, 0x00, 0x00, 0x00, 0x00, 0x00, 0x20, 0x0b, 0x00, 0x00, 0x02, 0x0a, 0x21,
    0x00, 0x00, 0x05, 0x00, 0x00, 0x00, 0x00, 0xc8, 0x00, 0x00, 0x38, 0xff, 0x01, 0x00, 0x08, 0x00,
    0x00, 0x01, 0xcc, 0x0f, 0x01, 0xf1, 0x0d, 0x01, 0x68, 0x00, 0x80, 0x08, 0xb8, 0x00, 0x00, 0x00,
    0x00, 0x0f, 0x89, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x01, 0x0f, 0x0d, 0x0e, 0x0e, 0x00,
    0x00, 0x02, 0xc7, 0xff, 0x9B, 0x00, 0x00, 0x00, 0x01, 0x00, 0x00
};

#define VL53_CONFIG_REG_BASE 0x002D
#define VL53_CONFIG_LEN      (sizeof(VL53_CONFIG))

#define REG_VHV_CONFIG_TIMEOUT  0x0008
#define REG_VHV_CONFIG_INIT     0x000B
#define REG_I2C_SLAVE_ADDR      0x0001
#define REG_SYSTEM_INT_CLEAR    0x0086
#define REG_MODE_START_STOP     0x0087
#define REG_GPIO_HV_MUX_CTRL    0x0030
#define REG_GPIO_TIO_HV_STATUS  0x0031
#define REG_RESULT_RANGE_MM     0x0096
#define REG_RESULT_RANGE_STATUS 0x0089
#define REG_RESULT_SIGNAL_KCPS  0x0098   /* PEAK_SIGNAL_COUNT_RATE_CROSSTALK_CORRECTED_MCPS_SD0 */
#define REG_RESULT_OSC_CALIB    0x00DE
#define REG_IDENTIFICATION_MODEL_ID 0x010F

/* 官方 SetDistanceMode / SetTimingBudgetInMs 用的那组，地址见
 * STSW-IMG009_v3.5.5 API/core/VL53L1X_api.h */
#define REG_PHASECAL_TIMEOUT_MACROP 0x004B
#define REG_TIMEOUT_MACROP_A        0x005E
#define REG_VCSEL_PERIOD_A          0x0060
#define REG_TIMEOUT_MACROP_B        0x0061
#define REG_VCSEL_PERIOD_B          0x0063
#define REG_VALID_PHASE_HIGH        0x0069
#define REG_INTERMEASUREMENT_PERIOD 0x006C
#define REG_WOI_SD0                 0x0078
#define REG_INITIAL_PHASE_SD0       0x007A

#define RANGE_START  0x40   /* bit6 = 1 开始测距 */
#define RANGE_STOP   0x00

/* 连续测距的最小间隔，ms。官方 SetInterMeasurementInMs 的 1.075 倍系数是
 * VCSEL 时钟和系统时钟的固定比值，照抄即可。 */
#define BHM_VL_INTERMEAS_MS 110

/*
 * 距离模式：1 = Short（近场），2 = Long（出厂默认）。
 *
 * 节点2 拿它测房屋模型缝隙，缝宽最大 20mm，选 Short：
 * TimingBudget 更短、VCSEL 周期更小，近场重复性比 Long 好。
 * 注意 Short 模式的量程上限只有约 130cm，超过就换回 2。
 */
#define BHM_VL_DISTANCE_MODE 1

static int g_bus_ready = 0;

/* 诊断用：记下最后一次 I2C 事务的错误码，静默失败点时打印它。
 * 常见值：0x80001314 = ERRCODE_I2C_ACK_ERR（从机不应答）
 *         0x80001301 = ERRCODE_I2C_ALREADY_INIT（无害）
 */
static errcode_t g_last_i2c_err = 0;

/* 写 3 字节：寄存器高 8 位、低 8 位、数据。一次事务一个 STOP，本来就是对的 */
static int vl_wr8(uint8_t addr, uint16_t reg, uint8_t val)
{
    uint8_t buf[3];
    buf[0] = (uint8_t)(reg >> 8);
    buf[1] = (uint8_t)(reg & 0xFF);
    buf[2] = val;

    i2c_data_t d = {0};
    d.send_buf = buf;
    d.send_len = sizeof(buf);
    g_last_i2c_err = uapi_i2c_master_write(VL53L1X_I2C_IDX, addr, &d);
    return (g_last_i2c_err == ERRCODE_SUCC) ? 0 : -1;
}

/* 写 4 字节：寄存器高 8 位、低 8 位、数据高 8 位、数据低 8 位。
 * SD_CONFIG__WOI_SD0 这类 16 位寄存器用它，一次事务一个 STOP。 */
static int vl_wr16(uint8_t addr, uint16_t reg, uint16_t val)
{
    uint8_t buf[4];
    buf[0] = (uint8_t)(reg >> 8);
    buf[1] = (uint8_t)(reg & 0xFF);
    buf[2] = (uint8_t)(val >> 8);
    buf[3] = (uint8_t)(val & 0xFF);

    i2c_data_t d = {0};
    d.send_buf = buf;
    d.send_len = sizeof(buf);
    g_last_i2c_err = uapi_i2c_master_write(VL53L1X_I2C_IDX, addr, &d);
    return (g_last_i2c_err == ERRCODE_SUCC) ? 0 : -1;
}

/* restart 读：先写 2 字节寄存器地址（不带 STOP），紧接着读 len 字节 */
static int vl_rd(uint8_t addr, uint16_t reg, uint8_t *rx, uint32_t len)
{
    uint8_t ra[2];
    ra[0] = (uint8_t)(reg >> 8);
    ra[1] = (uint8_t)(reg & 0xFF);

    i2c_data_t d = {0};
    d.send_buf = ra;
    d.send_len = sizeof(ra);
    d.receive_buf = rx;
    d.receive_len = len;
    g_last_i2c_err = uapi_i2c_master_writeread(VL53L1X_I2C_IDX, addr, &d);
    return (g_last_i2c_err == ERRCODE_SUCC) ? 0 : -1;
}

static int vl_rd8(uint8_t addr, uint16_t reg, uint8_t *val)
{
    return vl_rd(addr, reg, val, 1);
}

static int vl_rd16(uint8_t addr, uint16_t reg, uint16_t *val)
{
    uint8_t b[2] = {0};
    if (vl_rd(addr, reg, b, sizeof(b)) != 0) {
        return -1;
    }
    /* VL53L1X 寄存器一律高字节在前 */
    *val = (uint16_t)((b[0] << 8) | b[1]);
    return 0;
}

/* 写 6 字节：寄存器 2 字节 + 32 位数据（高字节在前）。
 * VL53L1_SYSTEM__INTERMEASUREMENT_PERIOD 是唯一的 DWord 配置寄存器。 */
static int vl_wr32(uint8_t addr, uint16_t reg, uint32_t val)
{
    uint8_t buf[6];
    buf[0] = (uint8_t)(reg >> 8);
    buf[1] = (uint8_t)(reg & 0xFF);
    buf[2] = (uint8_t)(val >> 24);
    buf[3] = (uint8_t)(val >> 16);
    buf[4] = (uint8_t)(val >> 8);
    buf[5] = (uint8_t)(val & 0xFF);

    i2c_data_t d = {0};
    d.send_buf = buf;
    d.send_len = sizeof(buf);
    g_last_i2c_err = uapi_i2c_master_write(VL53L1X_I2C_IDX, addr, &d);
    return (g_last_i2c_err == ERRCODE_SUCC) ? 0 : -1;
}

/* 确认这颗还在不在总线上。读得到 model id 就是活着，
 * 用来区分"真的掉线 / 地址撞车"和"瞬时 ACK 错"。 */
static void vl_alive_probe(uint8_t addr)
{
    uint16_t mid = 0;
    if (vl_rd16(addr, REG_IDENTIFICATION_MODEL_ID, &mid) == 0) {
        printf("[vl53] addr 0x%02x alive, model:0x%x\r\n", (unsigned)addr, (unsigned)mid);
    } else {
        printf("[vl53] addr 0x%02x gone, err:0x%x\r\n", (unsigned)addr, (unsigned)g_last_i2c_err);
    }
}

/* 列出总线上所有会应答的地址。两颗只上线一颗时，这行能直接看出
 * 是不是两颗都还挂在 0x29 —— 那样读的时候两边一起驱动总线，
 * 写看着成功、读必错，跟现场看到的现象一致。 */
void vl53l1x_scan(void)
{
    printf("[vl53] scan:");
    for (uint8_t a = 0x08; a < 0x78; a++) {
        uint8_t rx = 0;
        if (vl_rd(a, REG_IDENTIFICATION_MODEL_ID, &rx, 1) == 0) {
            printf(" 0x%02x", (unsigned)a);
        }
    }
    printf("\r\n");
}

static void vl_xshut_set(uint8_t gpio, int on)
{
    if (gpio == 0xFF) {
        return;
    }
    uapi_gpio_set_val(gpio, on ? GPIO_LEVEL_HIGH : GPIO_LEVEL_LOW);
}

/*
 * ST SW-IMG009 的 VL53L1X_SensorInit：写配置 -> 起一次测距等 ready ->
 * 清中断 -> 停测距 -> 回写 VHV。这一轮空跑的目的是让标定数据生效。
 * addr 是"当前还挂在 0x29 或已经改过"的地址，调用方负责保证此刻只有一颗在线上。
 */
static int vl_sensor_init(uint8_t addr)
{
    for (uint32_t i = 0; i < VL53_CONFIG_LEN; i++) {
        if (vl_wr8(addr, (uint16_t)(VL53_CONFIG_REG_BASE + i), VL53_CONFIG[i]) != 0) {
            printf("[vl53] write cfg 0x%02x fail\r\n", (unsigned)(VL53_CONFIG_REG_BASE + i));
            return -1;
        }
    }
    printf("[vl53] addr 0x%02x cfg %u bytes ok\r\n", (unsigned)addr, (unsigned)VL53_CONFIG_LEN);
    if (vl_wr8(addr, REG_MODE_START_STOP, RANGE_START) != 0) {
        printf("[vl53] addr 0x%02x RANGE_START fail, err:0x%x\r\n", (unsigned)addr, g_last_i2c_err);
        return -1;
    }

    /* 等首次测距完成。0x0030 bit4 是中断极性，0x0031 bit0 是 data ready */
    uint8_t pol = 0;
    if (vl_rd8(addr, REG_GPIO_HV_MUX_CTRL, &pol) != 0) {
        printf("[vl53] addr 0x%02x rd 0x0030 fail, err:0x%x\r\n", (unsigned)addr, g_last_i2c_err);
        return -1;
    }
    uint8_t want = (uint8_t)(!((pol & 0x10) >> 4));

    int rdy = 0;
    for (int i = 0; i < 3000 && !rdy; i++) {
        uint8_t st = 0;
        if (vl_rd8(addr, REG_GPIO_TIO_HV_STATUS, &st) != 0) {
            /* 两颗一起挂时这一读会偶发 ACK 错。先原样重读一次，
             * 成了就把"重试"打出来，不静默吞掉。 */
            if (vl_rd8(addr, REG_GPIO_TIO_HV_STATUS, &st) == 0) {
                printf("[vl53] addr 0x%02x rd 0x0031 retry ok at %d\r\n", (unsigned)addr, i);
            } else {
                printf("[vl53] addr 0x%02x rd 0x0031 fail at %d, err:0x%x\r\n",
                       (unsigned)addr, i, g_last_i2c_err);
                vl_alive_probe(addr);
                return -1;
            }
        }
        rdy = ((st & 0x01) == want) ? 1 : 0;
        if (!rdy) {
            osal_msleep(1);
        }
    }
    if (!rdy) {
        printf("[vl53] addr 0x%02x first ranging timeout\r\n", (unsigned)addr);
        return -1;
    }
    printf("[vl53] addr 0x%02x first ranging ok (want=%u)\r\n", (unsigned)addr, (unsigned)want);

    vl_wr8(addr, REG_SYSTEM_INT_CLEAR, 0x01);
    vl_wr8(addr, REG_MODE_START_STOP, RANGE_STOP);
    vl_wr8(addr, REG_VHV_CONFIG_TIMEOUT, 0x09);
    vl_wr8(addr, REG_VHV_CONFIG_INIT, 0x00);
    return 0;
}

/*
 * 只写测量参数，不发 RANGE_START。
 * 拆开是为了让两颗都初始化完再一起开始测距：一颗已经在连续测距时，
 * 另一颗去做"等首次测距完成"，另一颗的 I2C 会掉（0x80001314）。
 *
 * ---------------------------------------------------------------------------
 * 2026-11-06 重修。这个函数原来是坏的，而且坏得很隐蔽：
 *
 *   旧代码只写了 5 个字节，还全写错了地址：
 *     vl_wr8(addr, 0x0040, 0x02);   <- 0x0040 是保留区，不是 DistanceMode
 *     vl_wr8(addr, 0x005E, 0xcc);   <- 0x005E 是 TIMEOUT_MACROP_A_HI
 *     vl_wr8(addr, 0x005F, 0x0f);     这两笔把 MACROP_A 从 0x01CC 改成 0x0FCC
 *     vl_wr8(addr, 0x0061, 0xf1);   <- 0x0061 是 TIMEOUT_MACROP_B_HI
 *     vl_wr8(addr, 0x0062, 0x0d);     这两笔把 MACROP_B 从 0x01F1 改成 0x0DF1
 *
 *   VL53L1X 没有"DistanceMode"这个单一寄存器。官方 SetDistanceMode 写的是
 *   6 个寄存器（SW-IMG009 v3.5.5 API/core/VL53L1X_api.c:421-441），旧代码
 *   一个都没碰：PHASECAL_CONFIG__TIMEOUT_MACROP(0x004B)、
 *   RANGE_CONFIG__VCSEL_PERIOD_A(0x0060)、..._B(0x0063)、
 *   RANGE_CONFIG__VALID_PHASE_HIGH(0x0069)、SD_CONFIG__WOI_SD0(0x0078)、
 *   SD_CONFIG__INITIAL_PHASE_SD0(0x007A)。
 *
 *   而 vl_sensor_init 写的那 91 字节出厂配置里，这 6 个值本来就是对的
 *   （0x0A / 0x0F / 0x0D / 0xB8 / 0x0F0D / 0x0E0E，即 Long mode）。
 *   所以 vl_sensor_prep 不是"补设置"，是把已经写对的相位校准超时改坏——
 *   现场症状"流计数冻在 1、距离恒 0、峰值信号和相位还在跳"就是这么来的，
 *   不是目标贴镜头、也不是低于最小量程。当年那条"光学问题，改固件改不动"
 *   的结论是错的，特此更正。
 *
 * 现在的做法就是照官方序列写全 6 个寄存器。mode=1(Short) 用于近距测缝，
 * mode=2(Long) 是出厂默认。
 * ---------------------------------------------------------------------------
 */
static int vl_sensor_prep(uint8_t addr, uint8_t mode)
{
    int ret = 0;

    if (mode == 1) {
        /* Short distance mode，近场首选：MACROP 更短、VCSEL 周期更小 */
        ret |= vl_wr8(addr, REG_PHASECAL_TIMEOUT_MACROP, 0x14);
        ret |= vl_wr8(addr, REG_VCSEL_PERIOD_A, 0x07);
        ret |= vl_wr8(addr, REG_VCSEL_PERIOD_B, 0x05);
        ret |= vl_wr8(addr, REG_VALID_PHASE_HIGH, 0x38);
        ret |= vl_wr16(addr, REG_WOI_SD0, 0x0705);
        ret |= vl_wr16(addr, REG_INITIAL_PHASE_SD0, 0x0606);
        /* Short mode 的 TimingBudget 取值表和 Long mode 不一样，见官方
         * SetTimingBudgetInMs 的 switch。100ms 给最好的重复性，
         * 采样是 1s 一次，100ms 完全等得起。 */
        ret |= vl_wr16(addr, REG_TIMEOUT_MACROP_A, 0x02E1);
        ret |= vl_wr16(addr, REG_TIMEOUT_MACROP_B, 0x0388);
    } else {
        ret |= vl_wr8(addr, REG_PHASECAL_TIMEOUT_MACROP, 0x0A);
        ret |= vl_wr8(addr, REG_VCSEL_PERIOD_A, 0x0F);
        ret |= vl_wr8(addr, REG_VCSEL_PERIOD_B, 0x0D);
        ret |= vl_wr8(addr, REG_VALID_PHASE_HIGH, 0xB8);
        ret |= vl_wr16(addr, REG_WOI_SD0, 0x0F0D);
        ret |= vl_wr16(addr, REG_INITIAL_PHASE_SD0, 0x0E0E);
        ret |= vl_wr16(addr, REG_TIMEOUT_MACROP_A, 0x01CC);
        ret |= vl_wr16(addr, REG_TIMEOUT_MACROP_B, 0x01EA);
    }

    if (ret != 0) {
        printf("[vl53] addr 0x%02x prep mode%u fail, err:0x%x\r\n",
               (unsigned)addr, (unsigned)mode, g_last_i2c_err);
        return -1;
    }

    /*
     * 连续测距间隔。官方 SetInterMeasurementInMs：读 0x00DE 拿 OSC_CALIBRATE_VAL，
     * 取低 10 位当 ClockPLL，再写 ClockPLL * InterMeasMs * 1.075 到 0x006C。
     * 不写这个寄存器的话芯片用自己的默认间隔，和 TimingBudget 不匹配时
     * 会出现"起了测但结果寄存器总不更新"。
     */
    uint16_t osc = 0;
    if (vl_rd16(addr, REG_RESULT_OSC_CALIB, &osc) != 0) {
        printf("[vl53] addr 0x%02x rd 0x00DE fail, err:0x%x\r\n",
               (unsigned)addr, g_last_i2c_err);
        return -1;
    }
    uint32_t pll = (uint32_t)(osc & 0x3FF);
    uint32_t period = (uint32_t)(((uint64_t)pll * BHM_VL_INTERMEAS_MS * 1075) / 1000);
    if (vl_wr32(addr, REG_INTERMEASUREMENT_PERIOD, period) != 0) {
        printf("[vl53] addr 0x%02x wr 0x006C fail, err:0x%x\r\n",
               (unsigned)addr, g_last_i2c_err);
        return -1;
    }
    printf("[vl53] addr 0x%02x mode%u tb100ms im%ums pll:%u period:%u\r\n",
           (unsigned)addr, (unsigned)mode, (unsigned)BHM_VL_INTERMEAS_MS,
           (unsigned)pll, (unsigned)period);
    return 0;
}

/* 返回 vl_wr8 的结果：0 = 写成功，-1 = 写失败 */
static int vl_sensor_start(uint8_t addr)
{
    return vl_wr8(addr, REG_MODE_START_STOP, RANGE_START);
}

/* 主循环保活用：单独发一次 RANGE_START */
int vl53l1x_start(uint8_t addr)
{
    return vl_sensor_start(addr);
}

/* 读回 0x0087：0x40 = 正在连续测距，0x00 = 停着。
 * 结果寄存器从来没被写过（距离恒 0、status 恒 0x00）时，用这个分开
 * "根本没起测"和"起了又停"。 */
int vl53l1x_read_mode(uint8_t addr, uint8_t *mode)
{
    return vl_rd8(addr, REG_MODE_START_STOP, mode);
}

int vl53l1x_ping(uint8_t addr)
{
    uint16_t mid = 0;
    if (vl_rd16(addr, REG_IDENTIFICATION_MODEL_ID, &mid) != 0) {
        return -1;
    }
    return (mid == 0xEACC) ? 0 : -1;
}

int vl53l1x_read_mm(uint8_t addr, uint16_t *mm)
{
    uint16_t v = 0;
    if (vl_rd16(addr, REG_RESULT_RANGE_MM, &v) != 0) {
        return -1;
    }
    vl_wr8(addr, REG_SYSTEM_INT_CLEAR, 0x01);
    *mm = v;
    return 0;
}

/*
 * 0x0089 RESULT__RANGE_STATUS 的原始值是 5 位编码，不是用户状态。
 * 官方 VL53L1X_GetRangeStatus() 先 & 0x1F 再查这张表：
 *   static const uint8_t status_rtn[24] = { 255, 255, 255, 5, 2, 4, 1, 7, 3, 0,
 *       255, 255, 9, 13, 255, 255, 255, 255, 10, 6, 255, 255, 11, 12 };
 * 表来自 STSW-IMG009 v3.5.5 的 API/core/VL53L1X_api.c:154，一字未改。
 *
 * 直接拿原始值当状态用会错两处，都是实测踩到的：
 *   原始 0x09 -> 表里是 0（有效测距）。按原始值比 0 会把有效读数判成无效，
 *      crack_width2 永远不赋值，屏上一直显示"读数无效"。
 *   原始 0x00 -> 表里是 255（未定义）。芯片没被初始化、或从机不在时
 *      writeread 会返回 SUCC 加一缓冲区 0，按原始值比 0 反而成了"有效 0mm"，
 *      把死传感器洗成正常读数。
 * 255 是"这个码没有定义"，调用方按无效处理即可。
 */
static const uint8_t vl_status_rtn[24] = {
    255, 255, 255, 5, 2, 4, 1, 7, 3, 0,
    255, 255, 9, 13, 255, 255, 255, 255, 10, 6,
    255, 255, 11, 12
};

int vl53l1x_read_status(uint8_t addr, uint8_t *status)
{
    uint8_t raw = 0;
    if (vl_rd8(addr, REG_RESULT_RANGE_STATUS, &raw) != 0) {
        return -1;
    }
    raw &= 0x1F;
    *status = (raw < 24) ? vl_status_rtn[raw] : 255;
    return 0;
}

/*
 * 读峰值信号率，kcps。这是 ToF 排查的第一诊断量，比距离本身信息量大：
 *   signal ~ 0     -> 激光没打出去 / 窗口被挡 / 目标不在 FOV 内
 *   signal 正常     -> 光路通，问题在相位校准或阈值
 *   signal 很大     -> 目标贴镜头（近场饱和）
 * 距离读到 0 时先看这个数，能直接分开"没测到"和"测到了但算不出来"。
 */
int vl53l1x_read_signal_kcps(uint8_t addr, uint16_t *kcps)
{
    return vl_rd16(addr, REG_RESULT_SIGNAL_KCPS, kcps);
}

/*
 * VL53L1X 放开 XSHUT 后固件要 1.2ms 才起来，I2C 还要再等一下才应答。
 * 实测偶发"放开后只等 5ms 就 ping，整颗直接 no ack"——上一轮启动 B 全过，
 * 下一轮启动 B 连 ping 都不应，就是卡在这一步。多试几次，每次多等 5ms。
 * 返回用到第几次（0 = 第一次就中），-1 = 试满都不应。
 */
static int vl_ping_retry(uint8_t addr)
{
    for (int i = 0; i < 20; i++) {
        if (vl53l1x_ping(addr) == 0) {
            return i;
        }
        osal_msleep(5);
    }
    return -1;
}

/*
 * 单颗初始化：不碰 XSHUT，直接用 addr 上已有的这颗。
 *
 * 节点2 就是这个用法——只挂一颗 VL53L1X，XSHUT 脚没接，模块上电就在默认
 * 地址 0x29 上等着。vl53l1x_init2() 的双颗路径拿 xshut 参数同时当"按住复位"
 * 和"这颗要不要初始化"两个意思用，两个都传 0xFF 会一颗都不初始化，所以单颗
 * 场景必须走这个入口。
 *
 * 前提：调用方已经把 I2C 总线拉起来了（本函数只在自己没拉过时才拉一次）。
 * 返回 0 成功。
 */
/*
 * 把总线拉起来。调用方（节点2 的 bhm_sensors_init）通常已经 init 过同一条总线，
 * 此时 SDK 返回 ERRCODE_I2C_ALREADY_INIT 并走"只设波特率"的近路直接返回——
 * 总线本来就是好的，这不算失败。
 *
 * 曾经在这里只判 ERRCODE_SUCC，于是节点2 上每次初始化都在这一步 return -1，
 * ping / sensor_init / prep / start 一个都没做，传感器其实接线正确却"没上线"，
 * 后续每次读寄存器都拿到出厂默认值（status 0、距离 0、信号 0）。
 * 0x80001301 不是错误码，是"别人已经干过了"的通知码。
 */
static int vl_bus_up(void)
{
    if (g_bus_ready) {
        return 0;
    }
    uapi_pin_set_mode(VL53L1X_SCL_PIN, VL53L1X_PIN_MODE);
    uapi_pin_set_mode(VL53L1X_SDA_PIN, VL53L1X_PIN_MODE);
    uapi_pin_set_pull(VL53L1X_SCL_PIN, PIN_PULL_TYPE_UP);
    uapi_pin_set_pull(VL53L1X_SDA_PIN, PIN_PULL_TYPE_UP);

    errcode_t r = uapi_i2c_master_init(VL53L1X_I2C_IDX, VL53L1X_I2C_SPEED, 0);
    printf("[vl53] i2c bus%d init:0x%x\r\n", VL53L1X_I2C_IDX, r);
    if (r != ERRCODE_SUCC && r != ERRCODE_I2C_ALREADY_INIT) {
        return -1;
    }
    g_bus_ready = 1;
    return 0;
}

/*
 * 单颗初始化：不碰 XSHUT，直接用 addr 上已有的这颗。
 *
 * 节点2 就是这个用法——只挂一颗 VL53L1X，XSHUT 脚没接，模块上电就在默认
 * 地址 0x29 上等着。vl53l1x_init2() 的双颗路径拿 xshut 参数同时当"按住复位"
 * 和"这颗要不要初始化"两个意思用，两个都传 0xFF 会一颗都不初始化，所以单颗
 * 场景必须走这个入口。
 *
 * 前提：调用方已经把 I2C 总线拉起来了（本函数只在自己没拉过时才拉一次）。
 * 返回 0 成功。
 */
int vl53l1x_init_one(uint8_t addr)
{
    if (vl_bus_up() != 0) {
        return -1;
    }

    if (vl_ping_retry(addr) < 0) {
        printf("[vl53] addr 0x%02x no ack, err:0x%x\r\n", (unsigned)addr, g_last_i2c_err);
        vl53l1x_scan();
        return -1;
    }
    if (vl_sensor_init(addr) != 0) {
        printf("[vl53] addr 0x%02x sensor_init fail\r\n", (unsigned)addr);
        return -1;
    }
    if (vl_sensor_prep(addr, BHM_VL_DISTANCE_MODE) != 0) {
        printf("[vl53] addr 0x%02x prep fail\r\n", (unsigned)addr);
        return -1;
    }

    /* 写完 RANGE_START 立刻读回 0x0087 验：读起来不是 0x40 就再写一次。
     * 少了这一步，"写了 START 但芯片没起测"这种故障在日志上完全看不出来，
     * 只会表现成距离恒 0。 */
    for (int t = 0; t < 5; t++) {
        int r = vl_sensor_start(addr);
        uint8_t m = 0xFF;
        int mr = vl53l1x_read_mode(addr, &m);
        printf("[vl53] addr 0x%02x start try%d ret:%d mode:0x%02x\r\n",
               (unsigned)addr, t, r, (unsigned)m);
        if (r == 0 && mr == 0 && m == RANGE_START) {
            printf("[vl53] addr 0x%02x init ok\r\n", (unsigned)addr);
            return 0;
        }
        osal_msleep(20);
    }
    return -1;
}

int vl53l1x_init2(uint8_t xshut_a, uint8_t xshut_b)
{
    if (vl_bus_up() != 0) {
        return -1;
    }
    if (xshut_a != 0xFF) {
        /* set_dir 只设方向，不碰引脚复用；WS63 上 HAL_PIO_FUNC_GPIO = PIN_MODE_0，
         * 不显式切回去，脚可能留在别的功能上，set_dir 照样返回成功但拉不出去。 */
        errcode_t pm = uapi_pin_set_mode(xshut_a, PIN_MODE_0);
        errcode_t d = uapi_gpio_set_dir(xshut_a, GPIO_DIRECTION_OUTPUT);
        printf("[vl53] xshut_a gpio%u mode:0x%x dir:0x%x\r\n", (unsigned)xshut_a, pm, d);
    }
    if (xshut_b != 0xFF) {
        errcode_t pm = uapi_pin_set_mode(xshut_b, PIN_MODE_0);
        errcode_t d = uapi_gpio_set_dir(xshut_b, GPIO_DIRECTION_OUTPUT);
        printf("[vl53] xshut_b gpio%u mode:0x%x dir:0x%x\r\n", (unsigned)xshut_b, pm, d);
    }

    /* 先全部按住，等模块彻底断电（内部寄存器也会复位） */
    vl_xshut_set(xshut_a, 0);
    vl_xshut_set(xshut_b, 0);
    osal_msleep(10);

    int a_ok = 0;
    int b_ok = 0;

    /* 第一颗：放开，此时总线上只有它一个 0x29，先 ping 通再改地址 */
    vl_xshut_set(xshut_a, 1);
    osal_msleep(10);
    if (xshut_a != 0xFF) {
        int ra = vl_ping_retry(VL53L1X_I2C_ADDR);
        if (ra < 0) {
            printf("[vl53] A no ack at 0x29\r\n");
        } else {
            if (ra > 0) {
                printf("[vl53] A ping 0x29 ok after %d retry\r\n", ra);
            }
            if (vl_sensor_init(VL53L1X_I2C_ADDR) == 0) {
                vl_wr8(VL53L1X_I2C_ADDR, REG_I2C_SLAVE_ADDR, VL53L1X_ADDR_A);
                osal_msleep(1);
                if (vl53l1x_ping(VL53L1X_ADDR_A) == 0) {
                    if (vl_sensor_prep(VL53L1X_ADDR_A, BHM_VL_DISTANCE_MODE) != 0) {
                        printf("[vl53] A prep fail\r\n");
                    } else {
                        a_ok = 1;
                    }
                } else {
                    printf("[vl53] A readdr to 0x%02x fail\r\n", (unsigned)VL53L1X_ADDR_A);
                }
            } else {
                printf("[vl53] A sensor_init fail\r\n");
            }
        }
    }

    /* 第二颗：A 已经不在 0x29 了，现在放开 B 才不会撞车 */
    vl_xshut_set(xshut_b, 1);
    osal_msleep(10);
    if (xshut_b != 0xFF) {
        int rb = vl_ping_retry(VL53L1X_I2C_ADDR);
        if (rb < 0) {
            printf("[vl53] B no ack at 0x29\r\n");
        } else {
            if (rb > 0) {
                printf("[vl53] B ping 0x29 ok after %d retry\r\n", rb);
            }
            if (vl_sensor_init(VL53L1X_I2C_ADDR) == 0) {
                if (vl_sensor_prep(VL53L1X_ADDR_B, BHM_VL_DISTANCE_MODE) != 0) {
                    printf("[vl53] B prep fail\r\n");
                } else {
                    b_ok = 1;
                }
            } else {
                printf("[vl53] B sensor_init fail\r\n");
            }
        }
    }

    /* 扫描必须放在起测距之前：扫描会从 0x29/0x30 各读一次寄存器，
     * 而 VL53L1X 正在测距时被人读寄存器会打断测距序列，
     * 之后距离就一直冻在残值上不动（range status 变成 0x09 = SYNCRONISATION_INT）。
     * ST 的例程只在测距前读模型 ID，从来不在一颗正在测距的传感器上读。 */
    vl53l1x_scan();

    /* 都配置好了再开始测距。A 先起，隔一个测量周期再起 B，
     * 两颗的 VCSEL 别同时点火，共用 3.3V 上就不会叠加出峰。
     *
     * B 之前起不来：写完 RANGE_START 之后 status 恒 0x00（复位默认值），
     * 距离恒 0，说明结果寄存器从没被写过。这里写完立刻读回 0x0087 验，
     * 读起来不是 0x40 就再写一次，最多 5 轮。 */
    if (a_ok) {
        int r = vl_sensor_start(VL53L1X_ADDR_A);
        printf("[vl53] A start ret:%d err:0x%x\r\n", r, (unsigned)g_last_i2c_err);
    }
    if (b_ok) {
        osal_msleep(25);
        for (int t = 0; t < 5; t++) {
            int r = vl_sensor_start(VL53L1X_ADDR_B);
            errcode_t we = g_last_i2c_err;
            uint8_t m = 0xFF;
            int mr = vl53l1x_read_mode(VL53L1X_ADDR_B, &m);
            printf("[vl53] B start try%d ret:%d werr:0x%x mode:0x%02x\r\n",
                   t, r, (unsigned)we, (unsigned)m);
            if (r == 0 && mr == 0 && m == RANGE_START) {
                break;
            }
            osal_msleep(20);
        }
    }

    int ok = a_ok + b_ok;
    printf("[vl53] init done, online:%d\r\n", ok);
    return ok;
}
