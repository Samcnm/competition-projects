#include "bhm_alarm.h"
#include "securec.h"

/*
 * 阈值表。单位与遥测字段一致：倾角/加速度/温度/湿度是 0.01 单位，裂缝是 0.01mm，
 * 开关量通道的 enter/exit_ 是毫秒。
 *
 * enter[L] / exit_[L] 的下标就是档位，0 号（正常）恒 0 用不到；
 * exit_ 统一取 enter 的 4/5，留 20% 滞环，读数在门限附近抖动时不会两档来回翻。
 *
 * 一张表索引 hw_type(1..4)，每种硬件形态只填自己有的通道，其余 BHM_CH_NONE。
 * 合成节点(BHM_HW_COMPOSITE)目前没有实物，先把五类通道都开上——
 * 没有的传感器读回来是 0，落在门限以下，不会误报。
 *
 * 定值依据（赛题原文未给数值，按工程标准取）：
 *   裂缝   2026-11-06 起节点2 只有 VL53L1X 一条腿（K230D 改独立运行、不接节点2），
 *           传感器平贴模型表面、镜头朝向实体材料，所以判据是"非零即报警"：
 *           缝闭合读 0mm 不响，缝一开有距离就响，只给一档，依据见 [2] 表上的长注释。
 *           摄像头路线（K230D + YOLO11n-seg + 灰度剖面 FWHM）量得出真实缝宽，
 *           那时才按工程规范定档 0.3/1.0/3.0mm：GB 50010 的裂缝控制关注限值
 *           就在 0.2~0.3mm 一线，L1 取 0.3mm 是"缝已张开到规范开始关注"；
 *           L2 1.0mm、L3 3.0mm 对应 JGJ 125 危房鉴定里砌体裂缝的警告/限值档。
 *           再往前那组 5/10/15mm 是 VL53L1X"测到反射面的距离再取差值"时代的
 *           定值，量程和误差都不对，早已作废。
 *           注：ToF 这一帧 status 翻译后为 0 时节点才置 BHM_FLAG_CRACK2_VALID，
 *           通道整体不生效时不会把噪声当裂缝报。
 *   倾角   0.2°/0.5°/1.0°，倾斜监测常规关注档位。
 *   温度   35/40/45℃，设备与舱体温升包络（不是结构规范）。
 *   湿度   70%RH 是霉菌生长起始线，故 L1 取 70%；80% 加速金属锈蚀，90% 接近结露。
 *   加速度 100/500/1000 mg，即 0.1g/0.5g/1.0g：人员走动约 0.01~0.05g，
 *           敲门/敲击约 0.1~0.5g，装修电钻约 0.5~2g。
 *   烟雾   MQ-2 是可燃气体传感器不是烟火探测器，LM393 电位器阈值很粗，只给到 L2。
 *   倾角   结构监测的工程惯例是 0.2°/0.5°/1.0°（20/50/100）。节点3 的 MPU6050
 *           2026-11-06 已固定上墙，所以 [3] 表取的就是这一组。
 *           节点1 的 [1] 表 2026-11-06 起取 20°/45°/80°：那一侧驱动加了去皮，
 *           tilt_pitch 已经是"相对安装基准转过的角度"，两个基准姿态实测为
 *           水平摆放 0.00°（正常）和房屋倒下 90° 时 95.00°（彻底倒塌），
 *           阈值就排在这两者之间。详见 [1] 表上面的长注释。
 *
 * 加速度通道：vibration 由 MPU6050 填"去重力后的合加速度幅值"，单位 mg，
 * 每个本地周期连采 8 次取峰值（见 hal_bsp_mpu6050.c 的 mpu6050_read_motion）。
 * 静止时应为 0 或接近 0；如果上板看到静止就几百 mg，说明 DLPF 配得太宽或者
 * 模块没固定紧，先查硬件再看阈值。
 * 不能填原始幅值——原始幅值静止就有 1000mg，阈值就没法定了。也不能填单点值：
 * 单次冲击只持续几十毫秒，按 2s 去抖算永远升不了档，而电钻这类是持续的，
 * 所以必须是一个窗口内的持续量/峰值。
 */
#define BHM_CH_ANALOG(atype, mlvl, e1, e2, e3)                                            \
    { { 0, (e1), (e2), (e3) },                                                            \
      { 0, ((e1) *BHM_ALARM_HYST_NUM / BHM_ALARM_HYST_DEN),                                \
           ((e2) *BHM_ALARM_HYST_NUM / BHM_ALARM_HYST_DEN),                                \
           ((e3) *BHM_ALARM_HYST_NUM / BHM_ALARM_HYST_DEN) },                              \
      BHM_ALARM_DEBOUNCE_MS, BHM_ALARM_CLEAR_MS, (atype), (mlvl), BHM_CH_KIND_ANALOG, 1 }

/* 开关量：e1..e3 = 累计活跃多久算第 1..3 档，x1..x3 = 累计静默多久退出该档。
 *
 * e1 不能写 0：开关量通道的 enter[] 就是去抖时长本身，写 0 等于"第一次采样到
 * 活跃就升档"，一次抖动就能把档位顶起来。模拟量通道的去抖是 BHM_ALARM_DEBOUNCE_MS
 * (2000ms)，开关量按 1000ms 采样也就是 2 次，所以 e1 统一取 2000，两边语义对齐。
 * 退出时长取 BHM_ALARM_CLEAR_MS (3000ms)，同样和模拟量一致。
 */
#define BHM_CH_SW(atype, mlvl, e1, e2, e3, x1, x2, x3) \
    { { 0, (e1), (e2), (e3) }, { 0, (x1), (x2), (x3) }, 0, 0, (atype), (mlvl), BHM_CH_KIND_SW, 1 }

/* 脉冲式开关量（SW-420）。与 BHM_CH_SW 的唯一区别是 kind：静默时活跃时长按
 * sample_ms 衰减而不是清零，所以"敲一下停一下"的断续振动也能把档位攒上去。
 *
 * 阈值必须按节点端的判定间隔定。节点每 200ms 判一次（BHM_LOOP_PERIOD_MS，
 * 见 bhm_node.c 主循环），一次采样命中就给 hi_ms 加 200ms，所以 e1 = 200 表示
 * "采到一次活跃就升 L1"；网关每 2s 才收一帧，同样命中一次加 2000ms，
 * 但 FSM 一次只升一档，所以网关侧表现为"每收到一帧活跃遥测就升一档"。
 * 写成连续式的 1000/4000/6000 时，1s 采样粒度下一次命中就是 +1000ms，
 * L1 名义上是"连续活跃 1s"，实际是"采样点恰好落在活跃窗口里"——
 * SW-420 的导通窗口只有几十~几百毫秒，1s 采样大概率整个漏掉，一档都升不了。
 */
#define BHM_CH_SW_PULSE(atype, mlvl, e1, e2, e3, x1, x2, x3) \
    { { 0, (e1), (e2), (e3) }, { 0, (x1), (x2), (x3) }, 0, 0, (atype), (mlvl), BHM_CH_KIND_SW_PULSE, 1 }

#define BHM_CH_NONE \
    { { 0, 0, 0, 0 }, { 0, 0, 0, 0 }, 0, 0, 0, 0, BHM_CH_KIND_ANALOG, 0 }

/* 一行必须正好 8 个通道。C 会把数组缺掉的初始项静默补 0，所以表里少写一个
 * BHM_CH_NONE，编译器一声不响、整张表往后错一位：2026-11-05 节点3 少写了一个
 * NONE，湿度值(约 2700) 落进烟雾开关量通道，非零即"活跃"、永不释放，锁死 L2，
 * 蜂鸣器响个不停。用定参宏把个数钉死，少一个多一个都编译不过。
 *
 * 宏只吐 8 个值，花括号留在调用处：文件作用域的初始化器里放宏展开出来的
 * braced-group，GCC 会报 "braced-group within expression allowed only inside
 * a function"（试过，踩过）。 */
#define BHM_CH_ROW(a, b, c, d, e, f, g, h) a, b, c, d, e, f, g, h

/* 通道顺序必须与 bhm_alarm.h 的 bhm_ch_t 逐项对应：
 * 0 TILT 1 VIB 2 ACC 3 CRACK_A 4 CRACK_B 5 TEMP 6 HUMI 7 SMOKE */
static const bhm_alarm_cfg_set_t g_cfg[5] = {
    /* [0] hw_type 0 不存在。非法值也退回这里，等于"全部通道不生效" */
    { { BHM_CH_ROW(BHM_CH_NONE, BHM_CH_NONE, BHM_CH_NONE, BHM_CH_NONE,
                   BHM_CH_NONE, BHM_CH_NONE, BHM_CH_NONE, BHM_CH_NONE) } },

    /* [1] 倾斜振动节点：六轴出倾角与加速度，SW-420 出振动开关量。
       倾角原写成 200/500/1000，而 tilt_pitch 单位是 0.01°，实际成了 2°/5°/10°，
       比本意大了 10 倍；节点1 是占位分支从不赋值，所以之前没暴露。

       2026-11-06：节点1 的 MPU6050 模块已固定上墙（粘在房屋模型顶端），驱动加了
       去皮（mpu6050_tare_set），上电约 5 秒后把"房屋水平摆放"这个姿态记成零倾斜
       基准，所以 tilt_pitch 从此是**相对安装基准转过的角度**，不再是绝对倾角。
       两个基准姿态实测：
         水平摆放（正常）  -> 去皮后恒读 0.00°
         房屋倒下 90°      -> 相对基准 95.00°（模块粘贴角度和底座不水平吃掉一点）
       阈值就排在这两个基准之间：20° 已经明显歪，45° 倒了一半，80° 接近倒塌且
       留了余量在实测的 95° 之下。

       以前这里写 50/100/200（0.5/1.0/2.0°）是为了迁就"搁在桌上时桌面水平度能
       吃掉 0.2°"，结果水平摆放时稳定读 0.9°，正好落在 L1 的滞环死区
       （释放 0.4°、触发 1.0°）里——既不升也降不了，永久锁档，蜂鸣器响个不停。
       去皮把安装误差归零之后这个理由不成立，死区也不再被命中，所以按相对基准
       重新定值。别改回 20/50/100 的工程惯例值：那是给测绘基准上的真实建筑物用
       的，这台是手扶着演示的房屋模型，0.2° 一档会被手的抖动顶满。

       SW-420 用 BHM_CH_SW_PULSE 而不是 BHM_CH_SW：连续式按"活跃窗口必须跨过
       采样点"算，1s 采样粒度下敲一下桌子大概率整个窗口漏掉，用户看到的就是
       "太不容易触发"。脉冲式按 200ms 节拍累计，200ms 一档即"采到一次活跃"，
       敲一下就有 L1；持续振动 2s 到 L3；停下来 lo_ms 攒 3s 退一档。 */
    { { BHM_CH_ROW(BHM_CH_ANALOG(BHM_ALARM_TILT, 3, 2000, 4500, 8000),
                   BHM_CH_SW_PULSE(BHM_ALARM_VIB, 3, 200, 800, 2000, 3000, 3000, 3000),
                   BHM_CH_ANALOG(BHM_ALARM_ACC, 3, 100, 500, 1000),
                   BHM_CH_NONE, BHM_CH_NONE, BHM_CH_NONE, BHM_CH_NONE, BHM_CH_NONE) } },

    /* [2] 裂缝节点：VL53L1X 出距离（I2C），SW-420 出振动开关量。
       无加速度计，ACC 是 NONE；只有一个测量点，CRACK_A 是 NONE——
       K230D 2026-11-06 起改成独立运行、不接节点2，crack_width 恒 0。

       测法：传感器**平贴在模型表面、镜头朝向实体材料**，缝闭合时距离就是 0mm，
       缝一开才有距离。所以判据是"非零即报警"而不是工程规范的 0.3/1.0/3.0mm：
       enter[1] = 10 即 1mm（crack_width2 = mm × 10），读回任意非零距离就升 L1；
       exit_[1] = 8 即 0.8mm，只有读数回落到 0 才退档。
       只给一档（max_level = 1）：VL53L1X 数据手册 DocID031281 Rev 3 §3.3 写明
       最小量程 4cm，短于此"能探测到目标但测量不准"，Table 6/7/8 的测距误差
       ±20mm(暗场)/±25mm(环境光)。0~20mm 的缝整个量程比传感器自身误差还小，
       再细分档位分的是噪声不是缝宽，所以合成一档，只看"开没开"。
       想要恢复分级（或转成真实缝宽）必须先把镜头退后到离前面 ≥50mm，
       并把 enter 改回 300/1000/3000，详见 project_crack_k230d_route.md。

       注意 CRACK_VALID 的置位条件：节点在"ToF 这一帧 status 翻译后为 0"时置，
       没有 mm >= 40 的下限。下限本来是为了挡"低于 4cm 时返回 status 0 的垃圾值"，
       但本测点整个量程就是 0~20mm，加上限等于通道永远不生效。
       去抖仍走 BHM_ALARM_DEBOUNCE_MS(2s)，偶发野值响两声就停，不会误报。 */
    { { BHM_CH_ROW(BHM_CH_NONE,
                   BHM_CH_SW_PULSE(BHM_ALARM_VIB, 3, 200, 800, 2000, 3000, 3000, 3000),
                   BHM_CH_NONE,
                   BHM_CH_NONE,
                   BHM_CH_ANALOG(BHM_ALARM_CRACK, 1, 10, 0, 0),
                   BHM_CH_NONE, BHM_CH_NONE, BHM_CH_NONE) } },

    /* [3] 环境节点：AHT20 温湿度 + MQ-2 烟雾（MQ-2 是可燃气体传感器，不是烟火探测器，
       LM393 电位器阈值很粗，所以烟雾只给到 L2，别拿它当消防认证用）。
       烟雾 DOUT 悬空时读回来是低电平 = "一直有烟"，所以这一档的去抖必须留着：
       连续 2 秒活跃才升 L1、再 2 秒才升 L2。写 0 的话一次抖动就顶到 L1。
       TEMP 前面是 5 个 NONE 不是 4 个：CRACK_B 同样是环境节点没有的通道。

       前三通道（倾角/振动/加速度）恒为 NONE。2026-11-06 之前这里开过一阵，
       理由是"环境节点也接了 MPU6050 模块 + SW-420"——那是照节点1 抄分支抄出来的，
       板上根本没焊这两颗：翻所有节点3 抓包，开机 banner 里从来没有 mpu6050 init
       和 vib gpio13 两行，每一帧 tilt/vib 都是 0。节点3 只测环境，倾角和振动是
       节点1（BHM_HW_TILT_VIB）的活，裂缝是节点2（BHM_HW_CRACK）的活。

       更要紧的是悬空脚那半边：GPIO_13 上电配了上拉电阻，没焊 SW-420 时读回来恒为高，
       BHM_FLAG_VIB 每帧都置，网关侧脉冲 FSM 会把静默期也当成活跃期累计，振动告警
       锁在 L3 下不来，蜂鸣器一直响——和节点1 早先 GPIO_8 悬空导致常驻烟雾告警是
       同一个坑。节点侧已删掉读脚代码，网关侧这份表必须同步关，否则单靠网关判定
       一样会响。 */
    { { BHM_CH_ROW(BHM_CH_NONE, BHM_CH_NONE, BHM_CH_NONE,
                   BHM_CH_NONE, BHM_CH_NONE,
                   BHM_CH_ANALOG(BHM_ALARM_TEMP, 3, 3500, 4000, 4500),
                   BHM_CH_ANALOG(BHM_ALARM_HUMIDITY, 3, 7000, 8000, 9000),
                   BHM_CH_SW(BHM_ALARM_SMOKE, 2, 2000, 4000, 0, 3000, 3000, 0)) } },

    /* [4] 合成节点：多传感器合一，五类通道全开。裂缝门限同 [2] */
    { { BHM_CH_ROW(BHM_CH_ANALOG(BHM_ALARM_TILT, 3, 50, 100, 200),
                   BHM_CH_SW_PULSE(BHM_ALARM_VIB, 3, 200, 800, 2000, 3000, 3000, 3000),
                   BHM_CH_ANALOG(BHM_ALARM_ACC, 3, 100, 500, 1000),
                   BHM_CH_ANALOG(BHM_ALARM_CRACK, 3, 300, 1000, 3000),
                   BHM_CH_ANALOG(BHM_ALARM_CRACK, 3, 300, 1000, 3000),
                   BHM_CH_ANALOG(BHM_ALARM_TEMP, 3, 3500, 4000, 4500),
                   BHM_CH_ANALOG(BHM_ALARM_HUMIDITY, 3, 7000, 8000, 9000),
                   BHM_CH_SW(BHM_ALARM_SMOKE, 2, 2000, 4000, 0, 3000, 3000, 0)) } },
};

const bhm_alarm_cfg_set_t *bhm_alarm_cfg_get(uint8_t hw_num)
{
    if (hw_num > BHM_HW_COMPOSITE) {
        hw_num = 0;
    }
    return &g_cfg[hw_num];
}

void bhm_alarm_state_init(bhm_alarm_state_t *st)
{
    if (st == NULL) {
        return;
    }
    if (memset_s(st, sizeof(bhm_alarm_state_t), 0, sizeof(bhm_alarm_state_t)) != EOK) {
        return;
    }
    st->last_ch = -1; /* memset 抹成 0 会被当成 0 号通道，必须是"没有通道" */
}

/*
 * 模拟量单通道 FSM。一次调用最多升降一档，到位后两个计时器都清零：
 * 从 L1 直接窜到 L3 要走三次判定，现场看到的档位才是连续的。
 */
static void bhm_alarm_eval_analog(const bhm_alarm_ch_cfg_t *cfg, bhm_alarm_ch_st_t *st,
                                  int32_t value, uint32_t sample_ms)
{
    uint8_t lv = st->level;

    /* 计数器只在该动的时候长：能升才累计超阈时长，能降才累计恢复时长，
     * 否则一个长期正常的通道会把 lo_ms 攒到溢出。 */
    if (lv < cfg->max_level && value >= cfg->enter[lv + 1]) {
        st->hi_ms += sample_ms;
        st->lo_ms = 0;
        if (st->hi_ms >= cfg->enter_ms) {
            st->level = (uint8_t)(lv + 1);
            st->hi_ms = 0;
            st->lo_ms = 0;
        }
    } else if (lv > 0 && value <= cfg->exit_[lv]) {
        st->lo_ms += sample_ms;
        st->hi_ms = 0;
        if (st->lo_ms >= cfg->exit_ms) {
            st->level = (uint8_t)(lv - 1);
            st->hi_ms = 0;
            st->lo_ms = 0;
        }
    } else {
        /* 既没资格升也没资格降（比如在门限和释放值之间），两头都不算数 */
        st->hi_ms = 0;
        st->lo_ms = 0;
    }
}

/* 开关量单通道 FSM：value 非 0 即"正在活跃"，按累计时长分档。
 * kind == BHM_CH_KIND_SW_PULSE 时静默不清零，改为按 sample_ms 衰减：
 * SW-420 这类弹簧振动开关的导通窗口只有几十~几百毫秒，采样点之间的静默
 * 是常态而非"事件结束"，清零会让断续振动永远攒不到 enter。衰减同时保留了
 * "真的停下来之后几秒内归零"的语义，不会把一整天零星的抖动累成 L3。 */
static void bhm_alarm_eval_sw(const bhm_alarm_ch_cfg_t *cfg, bhm_alarm_ch_st_t *st,
                              int32_t value, uint32_t sample_ms)
{
    uint8_t lv = st->level;

    if (value != 0) {
        if (lv < cfg->max_level) {
            st->hi_ms += sample_ms;
        }
        st->lo_ms = 0;
    } else {
        if (lv > 0) {
            st->lo_ms += sample_ms;
        }
        if (cfg->kind == BHM_CH_KIND_SW_PULSE) {
            st->hi_ms = (st->hi_ms > sample_ms) ? (st->hi_ms - sample_ms) : 0;
        } else {
            st->hi_ms = 0;
        }
    }

    if (lv < cfg->max_level && (int64_t)st->hi_ms >= cfg->enter[lv + 1]) {
        st->level = (uint8_t)(lv + 1);
        st->hi_ms = 0;
        st->lo_ms = 0;
    } else if (lv > 0 && (int64_t)st->lo_ms >= cfg->exit_[lv]) {
        st->level = (uint8_t)(lv - 1);
        st->hi_ms = 0;
        st->lo_ms = 0;
    }
}

void bhm_alarm_eval(uint8_t hw_num, const bhm_telemetry_t *tel, uint32_t sample_ms,
                    bhm_alarm_state_t *st, const bhm_crack_cal_t *cal,
                    bhm_alarm_result_t *res)
{
    if (tel == NULL || st == NULL || res == NULL) {
        return;
    }

    const bhm_alarm_cfg_set_t *set = bhm_alarm_cfg_get(hw_num);

    /*
     * 裂缝通道双闸门。节点侧看基准有没有建好，网关侧看节点有没有置有效位。
     * 2026-11-11 起两个来源分开置位：
     *   BHM_FLAG_CRACK_VALID  -> crack_width  (K230D/UART)
     *   BHM_FLAG_CRACK2_VALID -> crack_width2 (VL53L1X/I2C)
     * 这里**任一有效就放行**，理由有两条：
     *   ① 通道表里两个裂缝通道都挂在同一个闸门上（[2] 表只用 CRACK_B，
     *      [4] 合成表两个都用），按帧判"这条腿有没有在出数"就够了；
     *   ② 向后兼容——旧固件的 ToF 腿只置 CRACK_VALID，若是严格按位分配，
     *      旧节点升上来之后裂缝通道会被整体关掉，告警静默失效。
     * 两个位都不置时通道按正常处理：传感器读数不合格时宁可不上线，不能误报。
     * 注：两条路线送来的都是可直接比较的量，不需要减基准，所以节点侧 cal
     * 传 NULL，自标定框架留给以后换回位移式测法的场合。
     */
    int crack_ok = ((tel->flags & (BHM_FLAG_CRACK_VALID | BHM_FLAG_CRACK2_VALID)) != 0) ? 1 : 0;
    if (cal != NULL) {
        crack_ok = (crack_ok && cal->ready) ? 1 : 0;
    }

    int32_t pitch = tel->tilt_pitch;
    int32_t roll = tel->tilt_roll;
    if (pitch < 0) {
        pitch = -pitch;
    }
    if (roll < 0) {
        roll = -roll;
    }

    /* 倾角取两轴里更陡的那个：结构倾斜只看最不利方向 */
    int32_t val[BHM_CH_NUM];
    val[BHM_CH_TILT] = (pitch > roll) ? pitch : roll;
    val[BHM_CH_VIB] = (tel->flags & BHM_FLAG_VIB) ? 1 : 0;
    val[BHM_CH_ACC] = tel->vibration;
    val[BHM_CH_CRACK_A] = tel->crack_width;
    val[BHM_CH_CRACK_B] = tel->crack_width2;
    val[BHM_CH_TEMP] = tel->temperature;
    val[BHM_CH_HUMI] = tel->humidity;
    val[BHM_CH_SMOKE] = (tel->flags & BHM_FLAG_SMOKE) ? 1 : 0;

    for (int i = 0; i < BHM_CH_NUM; i++) {
        const bhm_alarm_ch_cfg_t *cfg = &set->ch[i];
        bhm_alarm_ch_st_t *cst = &st->ch[i];

        if (!cfg->enabled || ((i == BHM_CH_CRACK_A || i == BHM_CH_CRACK_B) && !crack_ok)) {
            /* 不生效的通道必须把档位和计时器一起归零：节点换过硬件形态、
             * 或者裂缝基准被命令重置过，上一次锁存的 L3 不能一直粘着。 */
            cst->level = 0;
            cst->hi_ms = 0;
            cst->lo_ms = 0;
            continue;
        }

        if (cfg->kind == BHM_CH_KIND_SW || cfg->kind == BHM_CH_KIND_SW_PULSE) {
            bhm_alarm_eval_sw(cfg, cst, val[i], sample_ms);
        } else {
            bhm_alarm_eval_analog(cfg, cst, val[i], sample_ms);
        }
    }

    /* 总体档位取各通道最大值，责任通道取第一个达到该档位的 */
    uint8_t worst = 0;
    int worst_ch = -1;
    for (int i = 0; i < BHM_CH_NUM; i++) {
        if (st->ch[i].level > worst) {
            worst = st->ch[i].level;
            worst_ch = i;
        }
    }

    res->level = worst;
    res->ch = (int8_t)worst_ch;
    res->value = (worst_ch >= 0) ? val[worst_ch] : 0;
    res->alarm_type = (worst_ch >= 0) ? set->ch[worst_ch].alarm_type : 0;
    /* 边沿：档位升高，或者责任通道换人（L2 倾斜变成 L2 温度也算新情况） */
    res->rise = ((worst > st->level) || (worst > 0 && worst_ch != st->last_ch)) ? 1 : 0;

    st->level = worst;
    st->last_ch = (int8_t)worst_ch;
}

void bhm_crack_cal_init(bhm_crack_cal_t *cal)
{
    if (cal == NULL) {
        return;
    }
    if (memset_s(cal, sizeof(bhm_crack_cal_t), 0, sizeof(bhm_crack_cal_t)) != EOK) {
        return;
    }
}

/* 5 个元素取中位数：复制一份再排，不动调用方缓冲区 */
static uint16_t bhm_median5(const uint16_t *v)
{
    uint16_t t[BHM_CRACK_CAL_N];
    for (int i = 0; i < BHM_CRACK_CAL_N; i++) {
        t[i] = v[i];
    }
    for (int i = 1; i < BHM_CRACK_CAL_N; i++) {
        uint16_t k = t[i];
        int j = i - 1;
        while (j >= 0 && t[j] > k) {
            t[j + 1] = t[j];
            j--;
        }
        t[j + 1] = k;
    }
    return t[BHM_CRACK_CAL_N / 2];
}

int bhm_crack_cal_feed(bhm_crack_cal_t *cal, uint16_t raw_a, uint16_t raw_b)
{
    if (cal == NULL || cal->ready || cal->cnt >= BHM_CRACK_CAL_N) {
        return 0;
    }
    cal->buf_a[cal->cnt] = raw_a;
    cal->buf_b[cal->cnt] = raw_b;
    cal->cnt++;
    if (cal->cnt < BHM_CRACK_CAL_N) {
        return 0;
    }
    cal->base_a = bhm_median5(cal->buf_a);
    cal->base_b = bhm_median5(cal->buf_b);
    cal->ready = 1;
    return 1;
}

void bhm_crack_cal_reset(bhm_crack_cal_t *cal)
{
    if (cal == NULL) {
        return;
    }
    /* 只清进度和基准，buf 留着无所谓——cnt 归零后会被逐个覆盖 */
    cal->cnt = 0;
    cal->ready = 0;
    cal->base_a = 0;
    cal->base_b = 0;
}

const char *bhm_alarm_ch_name(int ch)
{
    static const char *name[BHM_CH_NUM] = {
        "TILT", "VIB", "ACC", "CRACK_A", "CRACK_B", "TEMP", "HUMI", "SMOKE"
    };
    if (ch < 0 || ch >= BHM_CH_NUM) {
        return "-";
    }
    return name[ch];
}
