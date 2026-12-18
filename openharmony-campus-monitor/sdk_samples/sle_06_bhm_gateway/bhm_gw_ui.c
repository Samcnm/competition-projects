#include "bhm_gw_ui.h"
#include "bhm_node_mgr.h"
#include "bhm_protocol.h"
#include "common_def.h"
#include "soc_osal.h"
#include "securec.h"
#include "i2c.h"
#include "hal_bsp_ssd1306.h"
#include "bhm_ws2812.h"

/*
 * 网关本地人机界面：SSD1306 状态屏 + 板载蜂鸣器。
 * 蜂鸣器驱动本身在共用的 bhm_buzzer.c，这里只管"什么时候该响、按哪个档位响"。
 *
 * 两页显示，自动切换：
 *   连接页（默认）  每个节点一行：硬件形态 + 在线状态
 *   告警页          有节点超阈或掉线时整屏换成最高优先级的那一条，恢复后自动回连接页
 *
 * 数据来源全部是现成接口，不自己维护第二份连接表：
 *   连接状态  bhm_node_info_of(node_id)，按 node_id 查而不是按槽位——
 *             屏幕上"节点2"那一行必须固定在第二行，节点重连换了槽位也不能串行。
 *   告警档位  bhm_gw_ui_note_alarm 从 SLE 回调线程收上来的最近一次判定结果。
 */

/* I2C1：SCL=GPIO_16，SDA=GPIO_15，功能模式 2，与各节点同一套。
 * OLED 挂在 0x3C，总线上只有这一颗器件，100k 足够。 */
#define BHM_GW_UI_I2C_BUS   1
#define BHM_GW_UI_I2C_SPEED 100000

/* OLED 只有 4 行（64 像素 / 16 像素行高） */
#define BHM_GW_UI_ROWS 4

/*
 * 每个节点最近一次阈值判定结果，下标就是 node_id（1..BHM_GW_UI_LIST_ROWS）。
 * 0 号槽闲置。由 SLE 回调线程写、主循环读。
 * 字段是一个个赋的，极端情况下可能读到"新档位 + 旧通道"的撕裂组合，
 * 后果只是某一帧 200ms 的刷新显示错一格，下一周期就纠正；
 * 为此加锁会把节点表那条链路也拖进来，不值得。
 */
typedef struct {
    uint8_t  seen; /* 收到过这个 node_id 的遥测才为 1 */
    uint8_t  level;
    uint8_t  alarm_type;
    int8_t   ch;
    int32_t  value;
} bhm_gw_ui_alarm_t;

static bhm_gw_ui_alarm_t g_alarm[BHM_GW_UI_LIST_ROWS + 1];

/* 一次轮询的屏幕快照：连接状态 + 告警档位，下标 = node_id */
typedef struct {
    uint8_t  state;
    uint8_t  hw;
    uint8_t  seen;
    uint8_t  level;
    uint8_t  alarm_type;
    int8_t   ch;
    int32_t  value;
} bhm_gw_ui_row_t;

/* 上一帧画到屏上的四行。内容没变的行不写 I2C——show_mix 一行要发几十个字节，
 * 200ms 全屏重绘会把总线占满，而屏上内容绝大多数时间是不变的。 */
static char g_shown[BHM_GW_UI_ROWS][BHM_GW_UI_LINE_MAX];
static uint8_t g_shown_valid;
static uint8_t g_oled_ok;

void bhm_gw_ui_note_alarm(uint8_t node_id, const bhm_alarm_result_t *res)
{
    if (node_id == 0 || node_id > BHM_GW_UI_LIST_ROWS || res == NULL) {
        return;
    }
    bhm_gw_ui_alarm_t *a = &g_alarm[node_id];
    a->alarm_type = res->alarm_type;
    a->ch = res->ch;
    a->value = res->value;
    a->seen = 1;
    a->level = res->level; /* 放最后写，见上面关于撕裂的说明 */
}

int bhm_gw_ui_init(void)
{
    /* 蜂鸣器先起来并自检：屏幕是 nice to have，声音才是预警本身。
     * 屏幕不在位上只打日志、把显示关掉，告警判定和蜂鸣器照常工作。 */
    bhm_buzzer_init();
    bhm_buzzer_selftest();

    /* 告警灯和蜂鸣器一样是"预警本体"，屏幕不在位也不能少。
     * 自己标定时序、自己自检，失败只打日志，不影响后面任何一步。 */
    bhm_ws2812_init();
    bhm_ws2812_selftest();

    uint32_t r = uapi_i2c_master_init(BHM_GW_UI_I2C_BUS, BHM_GW_UI_I2C_SPEED, 0);
    printf("[bhm] gw i2c bus%d init:0x%x\n", BHM_GW_UI_I2C_BUS, r);
    if (r != ERRCODE_SUCC) {
        printf("[bhm] gw oled skipped, i2c not up\n");
        g_oled_ok = 0;
        return 0;
    }

    /* ssd1306_init 自己会做 pinmux，但绝不初始化总线——速率听调用方的。
     * 它固定返回 ERRCODE_SUCC，屏幕在不在位上从这里看不出来，只能靠日志。 */
    uint32_t oled = ssd1306_init();
    printf("[bhm] gw oled init:0x%x\n", oled);
    g_oled_ok = 1;
    ssd1306_cls();
    ssd1306_show_mix(0, 0, "网关 启动");
    return 0;
}

/*
 * 把一行内容用空格补齐到 128 像素宽。
 *
 * ssd1306_show_mix 只往 GDDRAM 里写点、从不清行：告警页的"告警 L3"（50 像素）
 * 比连接页的"网关 在线 2/3"（94 像素）短，直接盖上去右边会残留上一页没盖住的
 * 半个字——2026-11-06 用户报的"节点异常之后 OLED 乱码"就是这个。
 * 补齐之后每一行都是整行重写，切页才干净。空格字模全 0，写进去等于把那几列熄掉。
 *
 * 算法与节点侧 bhm_node.c 的 bhm_oled_pad_line 一致：汉字 16 像素、半角 6 像素。
 * 网关这几行最宽 114 像素（"节点3 合成 离线"），补到 126 像素为止，
 * 没有任何汉字会伸到第 126 列以后，所以不存在补不到的角落。
 */
static void bhm_gw_ui_pad(char *line, size_t cap)
{
    size_t i = 0;
    uint16_t w = 0;
    while (line[i] != '\0' && i + 1 < cap) {
        unsigned char c = (unsigned char)line[i];
        if (c < 0x80) {
            w += 6;
            i += 1;
        } else {
            w += 16;
            i += (c >= 0xF0) ? 4 : ((c >= 0xE0) ? 3 : 2);
        }
    }
    while (w < 128 && i + 1 < cap) {
        line[i++] = ' ';
        w += 6;
    }
    line[i] = '\0';
}

/* 画一行，内容没变就不碰 I2C */
static void bhm_gw_ui_line(uint8_t row, const char *s)
{
    if (row >= BHM_GW_UI_ROWS || s == NULL) {
        return;
    }
    char line[BHM_GW_UI_LINE_MAX];
    if (memcpy_s(line, sizeof(line), s, strlen(s) + 1) != EOK) {
        return;
    }
    bhm_gw_ui_pad(line, sizeof(line));

    if (g_oled_ok && g_shown_valid && strcmp(g_shown[row], line) == 0) {
        return;
    }
    if (g_oled_ok) {
        ssd1306_show_mix(0, row, line);
    }
    if (memcpy_s(g_shown[row], sizeof(g_shown[row]), line, strlen(line) + 1) != EOK) {
        return;
    }
    g_shown_valid = 1;
}

/*
 * 一次把屏上这几个节点的状态全取回来。每个节点只加一次锁——
 * 分开查的话 3 个节点要加 9 次，而这是在 200ms 的循环里。
 */
static void bhm_gw_ui_snapshot(bhm_gw_ui_row_t *rows)
{
    for (uint8_t id = 1; id <= BHM_GW_UI_LIST_ROWS; id++) {
        bhm_gw_ui_row_t *r = &rows[id];
        r->state = BHM_NODE_IDLE;
        r->hw = 0;
        (void)bhm_node_info_of(id, &r->state, &r->hw);
        /*
         * 离线期间锁存的档位一律作废。否则节点拔电前停在 L2，重新插上、
         * 还没等到第一帧遥测的那一两秒里，屏上会挂着上一轮的 L2、蜂鸣器也响——
         * 用户看到的就是"报警忽有忽无"。回来后由新遥测重新建立。
         */
        if (r->state == BHM_NODE_OFFLINE) {
            g_alarm[id].level = 0;
            g_alarm[id].seen = 0;
        }
        r->seen = g_alarm[id].seen;
        r->level = g_alarm[id].level;
        r->alarm_type = g_alarm[id].alarm_type;
        r->ch = g_alarm[id].ch;
        r->value = g_alarm[id].value;
    }
}

/* 四种硬件形态的短名。两个字，加 node_id 和状态刚好塞满一行 128 像素 */
static const char *bhm_gw_ui_hw_name(uint8_t hw)
{
    switch (hw) {
        case BHM_HW_TILT_VIB:
            return "倾斜";
        case BHM_HW_CRACK:
            return "裂缝";
        case BHM_HW_ENVIRON:
            return "环境";
        case BHM_HW_COMPOSITE:
            return "合成";
        default:
            /* 没注册过就不知道硬件形态，两个连字符占位 */
            return "--";
    }
}

static const char *bhm_gw_ui_state_name(uint8_t state)
{
    switch (state) {
        case BHM_NODE_ONLINE:
            return "在线";
        case BHM_NODE_LINKED:
            /* SLE 已经连上但注册帧还没到，身份未定。说"连接"比说"在线"诚实 */
            return "连接";
        default:
            /* 掉线的和从没来过的，屏上都显示离线——对现场来说动作是一样的：去查那个节点 */
            return "离线";
    }
}

/* 通道中文名。字库里只有那三十几个字，选的都是现成的 */
static const char *bhm_gw_ui_ch_cn(int ch)
{
    switch (ch) {
        case BHM_CH_TILT:
            return "倾角";
        case BHM_CH_VIB:
            return "振动";
        case BHM_CH_ACC:
            return "加速度";
        case BHM_CH_CRACK_A:
            return "裂缝A";
        case BHM_CH_CRACK_B:
            return "裂缝B";
        case BHM_CH_TEMP:
            return "温度";
        case BHM_CH_HUMI:
            return "湿度";
        case BHM_CH_SMOKE:
            return "烟雾";
        default:
            return bhm_alarm_ch_name(ch);
    }
}

/*
 * 数值行。res->value 就是该通道本次的判定输入值，单位随通道变：
 * 模拟量都是 0.01 物理单位（除 100 显示），加速度是 mg 整数，
 * 开关量（振动/烟雾）的 value 只是 0/1，显示出来没有信息量，留空。
 * 这些值在 FSM 里都已经取过绝对值（倾角取两轴更陡的那个），不会是负数。
 */
static void bhm_gw_ui_value_str(int ch, int32_t v, char *out, uint32_t cap)
{
    int32_t ip = v / 100;
    int32_t fp = v % 100;
    if (fp < 0) {
        fp = -fp;
    }
    switch (ch) {
        case BHM_CH_TILT:
            (void)snprintf(out, cap, "%d.%02d度", (int)ip, (int)fp);
            break;
        case BHM_CH_ACC:
            (void)snprintf(out, cap, "%dmg", (int)v);
            break;
        case BHM_CH_CRACK_A:
        case BHM_CH_CRACK_B:
            (void)snprintf(out, cap, "%d.%02dmm", (int)ip, (int)fp);
            break;
        case BHM_CH_TEMP:
            (void)snprintf(out, cap, "%d.%02dC", (int)ip, (int)fp);
            break;
        case BHM_CH_HUMI:
            (void)snprintf(out, cap, "%u.%02u%%", (uint32_t)ip, (uint32_t)fp);
            break;
        default:
            out[0] = '\0';
            break;
    }
}

/* 一次候选告警。level 为 0 表示这个节点此刻不告警 */
typedef struct {
    uint8_t node_id;
    uint8_t level;
    uint8_t alarm_type;
    int8_t  ch;
    int32_t value;
    uint8_t offline; /* 1 = 掉线告警，没有通道和数值可显示 */
} bhm_gw_ui_pick_t;

static int bhm_gw_ui_better(const bhm_gw_ui_pick_t *a, const bhm_gw_ui_pick_t *b)
{
    if (a->level != b->level) {
        return a->level > b->level;
    }
    /* 档位相同按 node_id 升序，编号小的先处理，现场好找 */
    return a->node_id < b->node_id;
}

/*
 * 选出当前最该占屏的那一条。遍历顺序就是 node_id 升序，
 * 所以同档位时天然是编号小的赢，bhm_gw_ui_better 里那条只是把规则写明。
 */
static void bhm_gw_ui_pick(const bhm_gw_ui_row_t *rows, bhm_gw_ui_pick_t *out)
{
    out->node_id = 0;
    out->level = 0;
    out->alarm_type = 0;
    out->ch = -1;
    out->value = 0;
    out->offline = 0;

    for (uint8_t id = 1; id <= BHM_GW_UI_LIST_ROWS; id++) {
        const bhm_gw_ui_row_t *r = &rows[id];
        bhm_gw_ui_pick_t cand;
        cand.node_id = id;
        cand.offline = 0;

        if (r->state == BHM_NODE_OFFLINE) {
            /*
             * 掉线算 L3：网关已经 15s 收不到它任何报文，比任何传感器超阈都严重，
             * 此时这个节点完全失控。它自己的传感器档位不参与排序——
             * 读数已经停了，拿着上一轮锁存的档位一直报没意义。
             * 从没上线过（IDLE）不算告警，否则网关一启动就冲所有人响 L3。
             */
            cand.level = BHM_ALARM_LEVEL_MAX;
            cand.alarm_type = BHM_ALARM_NODE_OFF;
            cand.ch = -1;
            cand.value = 0;
            cand.offline = 1;
        } else if (r->state == BHM_NODE_ONLINE && r->seen && r->level > 0) {
            cand.level = r->level;
            cand.alarm_type = r->alarm_type;
            cand.ch = r->ch;
            cand.value = r->value;
        } else {
            continue;
        }

        if (out->level == 0 || bhm_gw_ui_better(&cand, out)) {
            *out = cand;
        }
    }
}

/* 连接页：表头给个总量，现场一眼看出少没少人 */
static void bhm_gw_ui_show_conn(const bhm_gw_ui_row_t *rows, int online)
{
    char line[BHM_GW_UI_LINE_MAX];
    (void)snprintf(line, sizeof(line), "网关 在线 %d/%d", online, BHM_GW_UI_LIST_ROWS);
    bhm_gw_ui_line(0, line);

    for (uint8_t id = 1; id <= BHM_GW_UI_LIST_ROWS; id++) {
        (void)snprintf(line, sizeof(line), "节点%d %s %s", (int)id, bhm_gw_ui_hw_name(rows[id].hw),
                       bhm_gw_ui_state_name(rows[id].state));
        bhm_gw_ui_line(id, line);
    }
}

/* 告警页：整屏只讲最高优先级的那一条，恢复后自动回连接页 */
static void bhm_gw_ui_show_alarm(const bhm_gw_ui_pick_t *p, int online)
{
    char line[BHM_GW_UI_LINE_MAX];
    (void)snprintf(line, sizeof(line), "告警 L%d", (int)p->level);
    bhm_gw_ui_line(0, line);

    if (p->offline) {
        (void)snprintf(line, sizeof(line), "节点%d 离线", (int)p->node_id);
        bhm_gw_ui_line(1, line);
        /* 空串会被补齐成整行空格，等于把这一行熄掉 */
        bhm_gw_ui_line(2, "");
    } else {
        (void)snprintf(line, sizeof(line), "节点%d %s", (int)p->node_id, bhm_gw_ui_ch_cn(p->ch));
        bhm_gw_ui_line(1, line);
        char val[BHM_GW_UI_LINE_MAX];
        bhm_gw_ui_value_str(p->ch, p->value, val, sizeof(val));
        bhm_gw_ui_line(2, val);
    }

    /* 第 3 行保留连接概况：报警归报警，别的节点还连着几个人得能看出来 */
    (void)snprintf(line, sizeof(line), "在线 %d/%d", online, BHM_GW_UI_LIST_ROWS);
    bhm_gw_ui_line(3, line);
}

void bhm_gw_ui_poll(void)
{
    bhm_gw_ui_row_t rows[BHM_GW_UI_LIST_ROWS + 1];
    bhm_gw_ui_snapshot(rows);

    /* 在线数只数屏上这几个节点，和显示出来的一致——数全体的话，
     * 真来个 4 号节点会显示成"在线 4/3"，分母对不上。 */
    int online = 0;
    for (uint8_t id = 1; id <= BHM_GW_UI_LIST_ROWS; id++) {
        if (rows[id].state == BHM_NODE_ONLINE) {
            online++;
        }
    }

    bhm_gw_ui_pick_t p;
    bhm_gw_ui_pick(rows, &p);

    /*
     * 蜂鸣器和灯先处理，再去画屏。
     * 画屏是同步 I2C，一行最多几十毫秒——放在声音前面会把 200ms 的节拍拖歪，
     * 听感就是"忽快忽慢"，用户 2026-11-09 报的"网关报警系统不稳定"。
     * 声音和灯是预警本体，优先级必须高于屏。
     *
     * 掉线是否驱动蜂鸣器由 BHM_GW_UI_BUZZ_ON_OFFLINE 决定：演示时拔掉一个
     * 节点就响，现场立刻知道。关掉它只是不响，屏上照旧显示离线。
     *
     * bhm_buzzer_poll 必须和 alarm_poll 同一个节拍跑。beep 只记一个截止点，
     * 到点没人调 poll 去停 PWM 组，组就一直在输出方波——2026-11-06 之前
     * 网关主循环里没有这一笔，节点掉线响起来之后再也停不下来。
     */
    uint8_t level = p.level;
    if (level > 0 && p.offline && !BHM_GW_UI_BUZZ_ON_OFFLINE) {
        level = 0;
    }
    bhm_buzzer_poll();
    bhm_buzzer_alarm_poll(level);
    bhm_ws2812_set_level(level);

    if (p.level > 0) {
        bhm_gw_ui_show_alarm(&p, online);
    } else {
        bhm_gw_ui_show_conn(rows, online);
    }
}
