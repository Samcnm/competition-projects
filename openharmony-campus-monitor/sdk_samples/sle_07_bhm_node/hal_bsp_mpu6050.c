#include "hal_bsp_mpu6050.h"
#include "common_def.h"
#include "errcode.h"
#include "gpio.h"
#include "i2c.h"
#include "pinctrl.h"
#include "securec.h"
#include "soc_osal.h"
#include "stdio.h"

static uint8_t g_bus = 1;
static uint8_t g_addr = 0;   /* 0 = 还没 init 成功，读函数据此直接失败 */

/*
 * 去皮基准：参考姿态（房屋水平摆放）下两个轴的角度，单位 0.01 度。
 *
 * 2026-11-12 改：原来存重力方向向量、只算"相对基准转过的总夹角"并把 roll
 * 写死成 0，导致云上 tilt_roll 永远是 0。现在两轴各自去皮：
 *   pitch = atan2(-ax, az) - 基准pitch
 *   roll  = atan2( ay, az) - 基准roll
 * 差值折回 -180..180 度。静止时两轴都读 0，倾斜时两个方向各自出数。
 * 取舍：模块转过 90° 以后再继续转，atan2 会绕到另一象限（当年用总夹角就是
 * 为了绕开这一点），界面上的数会跳；但本模型的演示范围是 ±30°，两轴读数
 * 才是用户要的，且告警看的是 max(|pitch|,|roll|)，大角度一样会触发。
 */
static int32_t g_tare_pitch_c;
static int32_t g_tare_roll_c;
static uint8_t g_tared;

static errcode_t mpu6050_wr(uint8_t reg, uint8_t val)
{
    uint8_t buf[2] = { reg, val };
    i2c_data_t data = { 0 };
    data.send_buf = buf;
    data.send_len = sizeof(buf);
    /* 和 mpu6050_rd 一样原样带回 errcode：调用方要拿 ACK_ERR/TIMEOUT 区分故障 */
    return uapi_i2c_master_write(g_bus, g_addr, &data);
}

/*
 * 读多个连续寄存器：先一次完整写事务把指针设到 reg，再一次完整读事务取数。
 * 这与 SDK 自带示例 demo/201_accelerometers/bsp_mpu6050.c 的读法逐字一致
 * （bsp_iic_master_write_data + bsp_iic_master_read_data，底层就是
 * uapi_i2c_master_write / uapi_i2c_master_read）。
 *
 * 曾经改成 uapi_i2c_master_writeread() 的"restart 读"（那是给 JY901P 铺的路），
 * 在本模块的 0x68 上读 WHO_AM_I 稳定返回 0x72 而不是 0x68：写阶段明明发成功了
 * （hal_i2c_v150_send_byte 会等 I2C_INT_DONE 才返回），指针就是没被选中。
 * 带 STOP 的两段式下 MPU-6050 的寄存器指针跨事务保持，这是它的既定行为。
 */
static errcode_t mpu6050_rd(uint8_t reg, uint8_t *buf, uint16_t len)
{
    i2c_data_t data = { 0 };
    data.send_buf = &reg;
    data.send_len = 1;
    /* 原样带回 errcode，不要在这里抹成 ERRCODE_FAIL：调用方只跟 ERRCODE_SUCC 比，
     * 而 0x80001314(ACK_ERR 没人应答) / 0x80001313(TIMEOUT 总线挂住) /
     * 0x80001300(NOT_INIT 总线没拉起来) 是三种完全不同的故障，修法不一样。 */
    errcode_t e = uapi_i2c_master_write(g_bus, g_addr, &data);
    if (e != ERRCODE_SUCC) {
        return e;
    }
    /* i2c_write_pre_check 要求 send_buf 非空且 send_len 非 0，清零后再走读事务 */
    data.send_buf = NULL;
    data.send_len = 0;
    data.receive_buf = buf;
    data.receive_len = len;
    return uapi_i2c_master_read(g_bus, g_addr, &data);
}

uint8_t mpu6050_addr(void)
{
    return g_addr;
}

static uint32_t mpu6050_isqrt64(uint64_t n);  /* 定义在文件后半，幅值判定要用 */

/*
 * WHO_AM_I 对不上时打一张寄存器指纹，并按"合加速度幅值≈1g"再认一次。
 *
 * 为什么需要第二条判据：0x68 上确实有器件在应答（否则读不会成功返回），
 * WHO_AM_I = 0x72 只能说明"读回来的这一个字节不对"，证明不了模块是坏的。
 * 而 sqrt(ax^2+ay^2+az^2) ≈ 16384 是六轴 IMU 唯一不随摆放角度改变的特征，
 * 它同时证明三件事——器件活着、寄存器指针选中了、读法是好的，比手册上
 * 一个字节更硬。窗口取 0.75g~1.25g，误收别的器件的概率极低。
 *
 * 返回 1 = 按这个形态收了这块器件；0 = 没收。
 */
static int mpu6050_try_motion_signature(void)
{
    static const uint8_t regs[] = { 0x00, 0x13, 0x19, 0x1A, 0x1B, 0x1C, 0x6B, 0x75 };
    uint8_t b[14] = { 0 };

    printf("[mpu] fp 0x%02x", (unsigned)g_addr);
    for (uint32_t i = 0; i < sizeof(regs); i++) {
        uint8_t v = 0;
        if (mpu6050_rd(regs[i], &v, 1) == ERRCODE_SUCC) {
            printf(" %02X=%02X", (unsigned)regs[i], (unsigned)v);
        } else {
            printf(" %02X=ER", (unsigned)regs[i]);
        }
    }
    printf("\r\n");

    /* 整块 0x3B..0x48 一次读完：加速度 6 字节 + 温度 2 + 陀螺仪 6。
     * 连温度一起打出来是为了多一个判据——温度寄存器在睡眠时同样读 0，
     * 醒过来会变成室温附近的值（约 0x1Axx ~ 0x2Axx），能佐证"确实醒了"。 */
    if (mpu6050_rd(MPU6050_REG_ACCEL_XOUT_H, b, sizeof(b)) != ERRCODE_SUCC) {
        return 0;
    }
    int32_t ax = (int16_t)(((uint16_t)b[0] << 8) | b[1]);
    int32_t ay = (int16_t)(((uint16_t)b[2] << 8) | b[3]);
    int32_t az = (int16_t)(((uint16_t)b[4] << 8) | b[5]);
    int16_t temp = (int16_t)(((uint16_t)b[6] << 8) | b[7]);
    printf("[mpu] raw %02X %02X %02X %02X %02X %02X %02X %02X %02X %02X %02X %02X %02X %02X\r\n",
           (unsigned)b[0], (unsigned)b[1], (unsigned)b[2], (unsigned)b[3],
           (unsigned)b[4], (unsigned)b[5], (unsigned)b[6], (unsigned)b[7],
           (unsigned)b[8], (unsigned)b[9], (unsigned)b[10], (unsigned)b[11],
           (unsigned)b[12], (unsigned)b[13]);
    printf("[mpu] acc x:%d y:%d z:%d temp:%d (0.01 degC, 0 = asleep)\r\n",
           (int)ax, (int)ay, (int)az, (int)temp);

    uint64_t sum = (uint64_t)ax * (uint64_t)ax + (uint64_t)ay * (uint64_t)ay +
                   (uint64_t)az * (uint64_t)az;
    uint32_t mag = mpu6050_isqrt64(sum);
    printf("[mpu] |a| %u LSB, 1g = %d LSB\r\n", (unsigned)mag, (int)MPU6050_ACCEL_SCALE_2G);
    return (mag >= 12288 && mag <= 20480) ? 1 : 0;
}

/*
 * 重拉总线用的速率，和 bhm_node.h 里节点1/节点3 的 BHM_I2C_SPEED 保持一致
 * （节点2 不编译本文件，那条是 400k）。deinit+init 之后必须用同一个值，
 * 否则 OLED 的时序会跟着变。
 */
#define MPU6050_I2C_SPEED 100000

static const char *mpu6050_err_tag(errcode_t e)
{
    if (e == ERRCODE_SUCC) {
        return "OK";
    }
    if (e == ERRCODE_I2C_ACK_ERR) {
        return "ACK_ERR";
    }
    if (e == ERRCODE_I2C_TIMEOUT) {
        return "TIMEOUT";
    }
    if (e == ERRCODE_I2C_NOT_INIT) {
        return "NOT_INIT";
    }
    return "FAIL";
}

/*
 * 上电把整条总线扫一遍。只用"1 字节写指针 + 1 字节读"这套在本板上已验证可通的
 * 操作，每个地址一个 errcode，原样打出来不做推断。存在的意义是把三种故障分开：
 *   0x68/0x69 通、0x3C 不通  总线好的，模块在，屏没插（设计如此，不是故障）
 *   四个地址全 TIMEOUT       总线卡住，先自愈再谈认模块
 *   只有 0x68/0x69 不通      总线好的，模块没上电或没接线
 *
 * 地址顺序刻意把 MPU 放最前：可选的屏和温湿度挂在后面，它们 NACK 之后 SDK 的
 * 轮询路径在地址段就返回、一个 STOP 都不发（见 bhm_node.c 里的同一段说明），
 * 拿一条刚被 NACK 的总线去抢 MPU 的事务没必要。
 */
static void mpu6050_bus_scan(void)
{
    static const uint8_t addrs[] = { 0x68, 0x69, 0x3C, 0x38 };
    uint8_t ptr = 0x00;

    printf("[mpu] bus%u scan", (unsigned)g_bus);
    for (uint32_t i = 0; i < sizeof(addrs); i++) {
        i2c_data_t d = { 0 };
        uint8_t v = 0;

        d.send_buf = &ptr;
        d.send_len = 1;
        errcode_t w = uapi_i2c_master_write(g_bus, addrs[i], &d);
        if (w != ERRCODE_SUCC) {
            printf(" %02X=w:%s", (unsigned)addrs[i], mpu6050_err_tag(w));
            continue;
        }

        /* 读事务要求 send 为空，清零后再走，和 mpu6050_rd 同一套写法 */
        d.send_buf = NULL;
        d.send_len = 0;
        d.receive_buf = &v;
        d.receive_len = 1;
        errcode_t r = uapi_i2c_master_read(g_bus, addrs[i], &d);
        if (r == ERRCODE_SUCC) {
            printf(" %02X=OK(%02X)", (unsigned)addrs[i], (unsigned)v);
        } else {
            printf(" %02X=r:%s", (unsigned)addrs[i], mpu6050_err_tag(r));
        }
    }
    printf("\r\n");
}

/*
 * 总线自愈。TIMEOUT 和 ACK_ERR 是两种相反的故障，修法也相反：
 *   ACK_ERR  0x80001314 = 这个地址没人应答，总线本身是好的，什么都别动
 *   TIMEOUT  0x80001313 = 3ms 内没等到 DONE 中断。SDK 轮询路径在地址段失败时
 *                         一个 STOP 都不发，总线会停在"已发起未收尾"的状态，
 *                         后面每一次事务都跟着超时——2026-11-06 10:36 那版就是
 *                         这个症状：0x68 和 0x69 双双 TIMEOUT。
 * 解法是把控制器整个重拉一遍。关键是 uapi_i2c_deinit 会把 hal 的 init 标志清掉，
 * 随后的 uapi_i2c_master_init 才会走 regs_init + reset_all_regs + cfg_clk 的
 * 完整路径；少了 deinit 那一笔，init 只会走"已初始化、只改波特率"的近路，
 * 寄存器一个都不会复位。
 */
static errcode_t mpu6050_bus_recover(void)
{
    errcode_t e = uapi_i2c_deinit(g_bus);
    printf("[mpu] bus%u deinit:%s\r\n", (unsigned)g_bus, mpu6050_err_tag(e));
    if (e != ERRCODE_SUCC) {
        return e;
    }
    e = uapi_i2c_master_init(g_bus, MPU6050_I2C_SPEED, 0);
    printf("[mpu] bus%u reinit:%s\r\n", (unsigned)g_bus, mpu6050_err_tag(e));
    return e;
}

errcode_t mpu6050_init(uint8_t bus)
{
    g_bus = bus;
    g_addr = 0;

    mpu6050_bus_scan();

    static const uint8_t candidates[] = { MPU6050_I2C_ADDR_ADO_LOW, MPU6050_I2C_ADDR_ADO_HIGH };
    for (uint32_t i = 0; i < sizeof(candidates); i++) {
        g_addr = candidates[i];

        /*
         * 先唤醒，再谈认不认。这一笔必须放在任何依赖数据寄存器的判定之前。
         *
         * MPU-6050 上电就是睡眠态（PWR_MGMT_1 读出 0x40，bit6 = SLEEP），
         * 睡眠时加速度/陀螺仪寄存器一律读 0。2026-11-06 上板指纹：
         *   6B=40  13=00 19=00 1A=00 1B=00 1C=00   acc x:0 y:0 z:0
         * 配置寄存器全是出厂默认 = 从没人写过；accel 全 0 = 器件睡着。
         * 原来的顺序是"读 WHO_AM_I -> 不符 -> 测合加速度幅值兜底 -> 才写唤醒"，
         * 兜底判据测的是一个睡着器件的加速度，永远得 0，12288..20480 的窗口
         * 必然落空——模块从落地起就没通过过一次，原因在这里，不在接线。
         *
         * 这一笔同时还是最好的探测：从机不应答会原样带回 ACK_ERR。
         */
        errcode_t w = mpu6050_wr(MPU6050_REG_PWR_MGMT_1, 0x00);
        if (w == ERRCODE_I2C_TIMEOUT) {
            /* 总线卡住才自愈。ACK_ERR 说明总线好着，重拉只会把旁边好的器件一起搞乱 */
            printf("[mpu] probe 0x%02x wake write -> %s, recovering bus\r\n",
                   (unsigned)g_addr, mpu6050_err_tag(w));
            if (mpu6050_bus_recover() != ERRCODE_SUCC) {
                continue;
            }
            mpu6050_bus_scan();
            w = mpu6050_wr(MPU6050_REG_PWR_MGMT_1, 0x00);
        }
        if (w != ERRCODE_SUCC) {
            printf("[mpu] probe 0x%02x wake write -> %s\r\n",
                   (unsigned)g_addr, mpu6050_err_tag(w));
            continue;
        }

        uint8_t id = 0;
        errcode_t e = mpu6050_rd(MPU6050_REG_WHO_AM_I, &id, sizeof(id));
        if (e != ERRCODE_SUCC) {
            printf("[mpu] probe 0x%02x WHO_AM_I read -> %s\r\n",
                   (unsigned)g_addr, mpu6050_err_tag(e));
            continue;
        }
        if (id != MPU6050_WHO_AM_I_VALUE) {
            printf("[mpu] addr 0x%02x WHO_AM_I 0x%02x, not MPU6050\r\n",
                   (unsigned)g_addr, (unsigned)id);
            /* WHO_AM_I 这一个字节对不上时，用合加速度幅值再认一次，判据见函数注释。
             * 此时器件已经唤醒，这个量测得出来了——上一版就是漏了这一点。 */
            if (mpu6050_try_motion_signature()) {
                printf("[mpu] addr 0x%02x accepted: |a|=1g, whoami 0x%02x ignored\r\n",
                       (unsigned)g_addr, (unsigned)id);
            } else {
                continue;
            }
        }

        /*
         * SMPLRT_DIV = 7：采样率 = 1kHz / (1 + 7) = 125Hz。
         * 取这个值而不是最快的一档：本节点的循环是 1s 一次，采那么快没有意义，
         * 而内部数字低通（CONFIG 的 DLPF_CFG）在采样率高时才有余量可配。
         *
         * CONFIG = 0x06：陀螺仪带宽 5Hz、加速度带宽 5Hz，滤掉桌面微振。
         * 这是 MPU6050 数据手册里"加速度带宽 5Hz、噪声 10mg"那一档，
         * 对 100mg 起判的振动通道刚好够用，滤得太狠会把该抓的冲击也抹平。
         *
         * ACCEL_CONFIG = 0x01：±2g。建筑振动关注 0.1g~1g，2g 量程分辨率
         * 16384 LSB/g，100mg = 1638 LSB，判 0.1g 有 16 倍余量。
         * GYRO_CONFIG = 0x18：±2000deg/s 不自检，本节点只用加速度算倾角，
         * 陀螺仪读出来是为了留观测口，不参与任何判定。
         *
         * 唤醒那笔（PWR_MGMT_1 = 0x00）已经写在上面了，这里不再重复。
         */
        (void)mpu6050_wr(MPU6050_REG_SMPLRT_DIV, 0x07);
        (void)mpu6050_wr(MPU6050_REG_CONFIG, 0x06);
        (void)mpu6050_wr(MPU6050_REG_ACCEL_CONFIG, MPU6050_ACCEL_FS_2G);
        (void)mpu6050_wr(MPU6050_REG_GYRO_CONFIG, 0x18);

        printf("[mpu] online addr 0x%02x, whoami 0x%02x, bus%u\r\n",
               (unsigned)g_addr, (unsigned)id, (unsigned)g_bus);
        return ERRCODE_SUCC;
    }

    printf("[mpu] no MPU6050 at 0x68/0x69 on bus%u\r\n", (unsigned)g_bus);
    g_addr = 0;
    return ERRCODE_FAIL;
}

errcode_t mpu6050_read_raw(mpu6050_raw_t *raw)
{
    if (g_addr == 0 || raw == NULL) {
        return ERRCODE_FAIL;
    }

    /* 加速度和陀螺仪寄存器连续：0x3B..0x42 是加速度，0x43..0x48 是陀螺仪。
     * 一次 writeread 从 0x3B 起读 14 字节全拿回来，比分成两次事务少一半总线开销。 */
    uint8_t buf[14] = { 0 };
    if (mpu6050_rd(MPU6050_REG_ACCEL_XOUT_H, buf, sizeof(buf)) != ERRCODE_SUCC) {
        printf("[mpu] read 0x3b fail, addr 0x%02x\r\n", (unsigned)g_addr);
        return ERRCODE_FAIL;
    }

    raw->acc_x = (int16_t)(((uint16_t)buf[0] << 8) | buf[1]);
    raw->acc_y = (int16_t)(((uint16_t)buf[2] << 8) | buf[3]);
    raw->acc_z = (int16_t)(((uint16_t)buf[4] << 8) | buf[5]);
    raw->gyro_x = (int16_t)(((uint16_t)buf[8] << 8) | buf[9]);
    raw->gyro_y = (int16_t)(((uint16_t)buf[10] << 8) | buf[11]);
    raw->gyro_z = (int16_t)(((uint16_t)buf[12] << 8) | buf[13]);
    return ERRCODE_SUCC;
}

/*
 * 整数 atan2，返回单位 0.01 度，范围 -18000..+18000。
 *
 * 不调 libm：WS63 没有 FPU，浮点是软模拟的，而且 liteos 侧 libm 能不能链进
 * 例程的链接脚本没法在不烧板的前提下验证。这里用 [0,1] 上的 minimax 多项式
 * 逼近 atan，再靠 atan(-z) = -atan(z)、atan(z) + atan(1/z) = 90 度折回全平面。
 * 多项式最大误差约 1e-4 rad = 0.006 度，倾角门限最小一档是 0.5 度，余量足够。
 */
static int32_t mpu6050_atan2_centi(int32_t y, int32_t x)
{
    int32_t ax = (x < 0) ? -x : x;
    int32_t ay = (y < 0) ? -y : y;
    if (ax == 0 && ay == 0) {
        return 0;
    }

    /*
     * z = min/max 归一到 [0,1]，Q16 定点。
     *
     * 中间量必须走 64 位。现在两个调用方（去皮/不去皮）喂的都是原始加速度
     * LSB，|值| <= 32768，num << 16 <= 2^31 本来就不溢；但这里曾经有一个
     * 量级大 2000 倍的调用方（去皮版喂叉积/点积，6.7e7），64 位是那时为它加的。
     * 2026-11-06 上板实测踩过：溢出后 z 从 65536 掉到几十，多项式退化成常数，
     * 于是 0° 和 90° 读得对（那两个方向 num 恰好接近 0），1°~89° 全塌成 0.0x°
     * 或直接跳到 90°——现场看到的就是"水平 0 度、竖直 90 度、斜着拿也显示 0 度"。
     * z 最大 65536，z*z 到 2^32 同样溢，所以平方也得用 64 位。
     */
    uint32_t num = (uint32_t)((ax < ay) ? ax : ay);
    uint32_t den = (uint32_t)((ax < ay) ? ay : ax);
    uint32_t z = (uint32_t)(((uint64_t)num << 16) / den);    /* Q16, 0..65536 */
    uint32_t z2 = (uint32_t)(((uint64_t)z * z) >> 16);       /* Q16, z^2 */

    /* 系数按 Q16 定点：0.9998660 / -0.3302995 / 0.1801410 / -0.0851330 / 0.0208351 */
    int64_t poly = 1365;
    poly = -5579 + ((poly * (int64_t)z2) >> 16);
    poly = 11806 + ((poly * (int64_t)z2) >> 16);
    poly = -21649 + ((poly * (int64_t)z2) >> 16);
    poly = 65527 + ((poly * (int64_t)z2) >> 16);

    /* rad_q16 = z * poly，再乘 18000/pi（Q16 下即 5729.58）折成 0.01 度 */
    int64_t rad_q16 = ((int64_t)z * poly) >> 16;
    int32_t base = (int32_t)((rad_q16 * 5730) >> 16);

    /* atan 只覆盖第一象限，另半边靠 90 度折回来 */
    if (ay > ax) {
        base = 9000 - base;
    }

    if (x >= 0) {
        return (y >= 0) ? base : -base;
    }
    return (y >= 0) ? (18000 - base) : (base - 18000);
}

/* 64 位整数开方，逐位定根。牛顿法要除，32 位 RISC-V 上硬件除法慢 */
static uint32_t mpu6050_isqrt64(uint64_t n)
{
    uint64_t res = 0;
    uint64_t bit = 1ULL << 62;

    while (bit > n) {
        bit >>= 2;
    }
    while (bit != 0) {
        if (n >= res + bit) {
            n -= res + bit;
            res = (res >> 1) + bit;
        } else {
            res >>= 1;
        }
        bit >>= 2;
    }
    return (uint32_t)res;
}

void mpu6050_tare_set(void)
{
    mpu6050_raw_t raw;

    if (mpu6050_read_raw(&raw) != ERRCODE_SUCC) {
        return;
    }
    /* 读数全零（器件没醒）时不建基准，否则两个角都恒等于基准值 */
    if (raw.acc_x == 0 && raw.acc_y == 0 && raw.acc_z == 0) {
        return;
    }
    /* 基准就是当前姿态的两个轴角，之后只报"相对这个姿态转了多少" */
    g_tare_pitch_c = mpu6050_atan2_centi(-raw.acc_x, raw.acc_z);
    g_tare_roll_c = mpu6050_atan2_centi(raw.acc_y, raw.acc_z);
    g_tared = 1;
}

uint8_t mpu6050_tared(void)
{
    return g_tared;
}

void mpu6050_calc_motion(const mpu6050_raw_t *raw, mpu6050_motion_t *out)
{
    if (raw == NULL || out == NULL) {
        return;
    }

    if (g_tared) {
        /*
         * 去皮：两个轴各自报"相对基准转了多少"，这样云上的 tilt_pitch 和
         * tilt_roll 都有真实读数（2026-11-12 用户要求 tilt_roll 也要有数据）。
         *
         * 以前只报总夹角、roll 恒 0，是为了绕开"转过 90° 后 atan2 绕象限"：
         * 房屋从水平放到倒下，总夹角读 95°，两轴分量会算成 163°。取舍换过来了
         * ——演示范围 ±30° 内两轴读数准确，超过 90° 后数值会跳，但告警看的是
         * max(|pitch|,|roll|)，大角度一样会触发，不会漏报。
         */
        int32_t p = mpu6050_atan2_centi(-raw->acc_x, raw->acc_z) - g_tare_pitch_c;
        int32_t r = mpu6050_atan2_centi(raw->acc_y, raw->acc_z) - g_tare_roll_c;

        /* 差值折回 -180.00 .. +180.00 度 */
        if (p > 18000) {
            p -= 36000;
        } else if (p < -18000) {
            p += 36000;
        }
        if (r > 18000) {
            r -= 36000;
        } else if (r < -18000) {
            r += 36000;
        }

        out->pitch = (int16_t)p;
        out->roll = (int16_t)r;
    } else {
        /*
         * 倾角：绕 Y 轴的是 pitch，绕 X 轴的是 roll。
         *   roll  = atan2(ay, az)    —— 左高右低为正
         *   pitch = atan2(-ax, az)   —— 低头为负
         * 取 az 作分母而不是 sqrt(ay^2+az^2)：静止时 az ≈ 1g，动态时也够用，
         * 且少一次开方。az 接近 0（传感器立起来）时两个角都饱和到 ±90，不发散。
         */
        out->roll = (int16_t)mpu6050_atan2_centi(raw->acc_y, raw->acc_z);
        out->pitch = (int16_t)mpu6050_atan2_centi(-raw->acc_x, raw->acc_z);
    }

    /*
     * 去重力后的合加速度幅值，单位 mg。
     * 直接对三轴取模再减 1g：静止时模就是 1000mg，减完剩 0；受冲击时模变大，
     * 差值就是冲击强度。不需要先估出重力方向——那要求传感器基本不动，
     * 而"在动的时候也要能测"正是这个通道存在的理由。
     *
     * 必须填这个量而不是原始幅值：原始幅值静止就有 1000mg，阈值就没法定了。
     * 也必须填一个持续量而不是单点：单次冲击只持续几十毫秒，按 2s 去抖算
     * 永远升不了档，而电钻这类是持续的。所以调用方要在 1 秒窗口里取峰值。
     *
     * 平方和最大 3 * (32768^2) ≈ 3.2e9，超出 int32，中间量走 64 位。
     */
    int32_t ax = raw->acc_x;
    int32_t ay = raw->acc_y;
    int32_t az = raw->acc_z;
    uint64_t sum = (uint64_t)ax * (uint64_t)ax + (uint64_t)ay * (uint64_t)ay +
                   (uint64_t)az * (uint64_t)az;
    uint32_t mag_lsb = mpu6050_isqrt64(sum);

    /* LSB -> mg：mag_lsb / 16384 * 1000 */
    uint32_t mag_mg = (uint32_t)(((uint64_t)mag_lsb * MPU6050_ONE_G_MG) / MPU6050_ACCEL_SCALE_2G);
    out->vib_mg = (uint16_t)((mag_mg > MPU6050_ONE_G_MG) ? (mag_mg - MPU6050_ONE_G_MG) : 0);
}

errcode_t mpu6050_read_motion(mpu6050_motion_t *out)
{
    if (out == NULL) {
        return ERRCODE_FAIL;
    }

    mpu6050_raw_t raw = { 0 };
    if (mpu6050_read_raw(&raw) != ERRCODE_SUCC) {
        return ERRCODE_FAIL;
    }

    /*
     * 采样窗口。节点主循环是 1 秒一次，单次读只能看到 125Hz 下 8ms 的瞬间，
     * 而敲门/冲击只持续几十毫秒——正好落在采样间隙里就永远抓不到。
     * 所以每个周期连采 BHM_MPU_BURST_N 次，窗口约 80ms。
     *
     * 取峰值而不是均值：均值会把一次强冲击摊薄到门限以下，而振动通道的语义
     * 就是"这一秒里出现过多大的振动"。倾角取最后一次读数——倾角是慢变量，
     * 80ms 内不会变，没必要也取极值（取极值反而会把冲击瞬间的假倾角报上去）。
     *
     * 中途读失败就带着已经采到的峰值返回：总比整周期报 0 好，而 0 会被
     * 上层当成"没有振动"，正好是最坏的误判方向。
     */
    uint16_t peak_mg = 0;
    for (int i = 1; i < BHM_MPU_BURST_N; i++) {
        mpu6050_motion_t m = { 0 };
        mpu6050_calc_motion(&raw, &m);
        if (m.vib_mg > peak_mg) {
            peak_mg = m.vib_mg;
        }
        osal_msleep(BHM_MPU_BURST_GAP_MS);
        if (mpu6050_read_raw(&raw) != ERRCODE_SUCC) {
            break;
        }
    }
    /* 循环条件不满足（i 到顶）时最后一次 raw 还没算过，补上 */
    mpu6050_calc_motion(&raw, out);
    if (out->vib_mg > peak_mg) {
        peak_mg = out->vib_mg;
    }
    out->vib_mg = peak_mg;
    return ERRCODE_SUCC;
}
