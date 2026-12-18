#include "bhm_buzzer.h"
#include "common_def.h"
#include "soc_osal.h"
#include "pinctrl.h"
#include "pwm.h"
#include "errcode.h"

/*
 * 板载蜂鸣器走 PWM3(GPIO_3)，绑定到 PWM 组 3。
 * WS63 的 PWM 是 V151 架构：uapi_pwm_stop() / uapi_pwm_update_duty_ratio() 只在 V150 有，
 * 起停只能走组——uapi_pwm_start_group() / uapi_pwm_stop_group()。
 * 通道只 open 一次、中断只注册一次（见 bhm_buzzer_init），之后纯靠组起停。
 * 别改成"每次蜂鸣 open、结束 close"：close 内部会 set_action(group, STOP)，
 * 还会 osal_irq_free 掉 PWM_ABNOR/PWM_CFG 两个中断号，第二次 open 后再
 * osal_irq_request 就再也起不来了——实测自检只剩第一声。sle_03 红外遥控
 * bsp/remoteInfrared.c 就是这个"开一次、反复起停组"的套路。
 * 非阻塞：只记一个截止 jiffies，由主循环 bhm_buzzer_poll() 收尾，
 * 不在读传感器或组帧的路径上睡死。
 */
static uint32_t g_buzzer_off_at; /* 0 表示当前不响 */
static uint8_t g_buzzer_ready;   /* init 全绿才允许起停 */

/* 周期装载中断的回调。必须有：hal_pwm_v151_init 会去掉中断屏蔽，
 * 但 OS 侧 IRQ 是 uapi_pwm_register_interrupt 里才 osal_irq_request 的；
 * 不注册的话标志位没人清。内容留空，清标志的活 hal_pwm_v151_irq_handler 已经干了。 */
static errcode_t bhm_buzzer_pwm_cb(uint8_t channel)
{
    unused(channel);
    return ERRCODE_SUCC;
}

void bhm_buzzer_init(void)
{
    g_buzzer_off_at = 0;
    g_buzzer_ready = 0;
    errcode_t m = uapi_pin_set_mode(BHM_BUZZER_PIN, BHM_BUZZER_PIN_MODE);
    errcode_t i = uapi_pwm_init();
    uint8_t ch = BHM_BUZZER_PWM_CH;
    /* 通道→组的绑定只做一次：uapi_pwm_set_group 发现该位已被某组占用会直接返回失败 */
    errcode_t g = uapi_pwm_set_group(BHM_BUZZER_PWM_GROUP, &ch, 1);
    /* repeat=true 才会让 hal_pwm_v151_set_group_en 跳过"起手就把通道禁掉"那段，
     * 输出才是连续方波；cycles=1 与例程保持一致。 */
    pwm_config_t cfg = {BHM_BUZZER_LOW_TICKS, BHM_BUZZER_HIGH_TICKS, 0, 1, true};
    errcode_t o = uapi_pwm_open(BHM_BUZZER_PWM_CH, &cfg);
    errcode_t r = uapi_pwm_register_interrupt(BHM_BUZZER_PWM_CH, bhm_buzzer_pwm_cb);
    g_buzzer_ready = ((m | i | g | o | r) == ERRCODE_SUCC) ? 1 : 0;
    printf("[bhm] buzzer gpio%d pwm%d grp%d mode:0x%x init:0x%x group:0x%x open:0x%x irq:0x%x\n",
           BHM_BUZZER_PIN, BHM_BUZZER_PWM_CH, BHM_BUZZER_PWM_GROUP, m, i, g, o, r);
}

void bhm_buzzer_beep(uint16_t ms)
{
    if (ms == 0 || !g_buzzer_ready) {
        return;
    }
    if (uapi_pwm_start_group(BHM_BUZZER_PWM_GROUP) != ERRCODE_SUCC) {
        return;
    }
    /* 已经在响就顺延截止点，等于重新计时 */
    g_buzzer_off_at = osal_get_jiffies() + osal_msecs_to_jiffies(ms);
}

void bhm_buzzer_poll(void)
{
    if (g_buzzer_off_at == 0) {
        return;
    }
    if ((int32_t)(osal_get_jiffies() - g_buzzer_off_at) >= 0) {
        (void)uapi_pwm_stop_group(BHM_BUZZER_PWM_GROUP);
        g_buzzer_off_at = 0;
    }
}

/* 上电自检：连响几声，烧完固件先听这个确认接线和极性对不对 */
void bhm_buzzer_selftest(void)
{
    for (int i = 0; i < BHM_BUZZER_SELF_TEST_CNT; i++) {
        bhm_buzzer_beep(BHM_BUZZER_ON_MS);
        osal_msleep(BHM_BUZZER_ON_MS + 150);
        bhm_buzzer_poll();
    }
}

int bhm_buzzer_active(void)
{
    return (g_buzzer_off_at != 0) ? 1 : 0;
}

/*
 * 告警蜂鸣节奏驱动。挂在主循环里，和 bhm_buzzer_poll 一样同一个节拍跑，
 * 自己不睡、不发 PWM，只是到点调一次 bhm_buzzer_beep。
 * 蜂鸣器只有一个所有者：这里。谁在别处直接调 bhm_buzzer_beep，
 * 就会和告警节奏抢同一个蜂鸣器，听起来忽快忽慢。
 */
static uint32_t g_alarm_arm_at; /* 下一次该起响的时刻 */
static uint8_t g_alarm_armed;   /* 0 = 当前没在按节奏排程，升档时要立刻响第一声 */

void bhm_buzzer_alarm_poll(uint8_t level)
{
    if (!g_buzzer_ready) {
        return;
    }
    if (level == 0) {
        g_alarm_armed = 0;
        /*
         * 立刻收声，不等上一声自然到期。升档时要"立刻响第一声"，
         * 降档要的就是"立刻没声"——告警解除后还拖完剩下的几百毫秒很难听，
         * 而 bhm_buzzer_poll 的截止点逻辑是"到点才停"，等不到那么准。
         * off_at 非 0 只可能是 beep 起过组且还没被 poll 收尾，所以这里停的是真在响的组。
         */
        if (g_buzzer_off_at != 0) {
            (void)uapi_pwm_stop_group(BHM_BUZZER_PWM_GROUP);
            g_buzzer_off_at = 0;
        }
        return;
    }

    uint32_t now = osal_get_jiffies();
    if (!g_alarm_armed) {
        /* 刚升档：不等一个周期，立刻响第一声，现场才知道真的报警了 */
        g_alarm_armed = 1;
        g_alarm_arm_at = now;
    }
    if ((int32_t)(now - g_alarm_arm_at) < 0) {
        return;
    }

    uint16_t on_ms;
    uint32_t gap_ms;
    if (level >= BHM_ALARM_LEVEL_MAX) {
        on_ms = BHM_ALARM_BUZZ_L3_MS;
        gap_ms = BHM_ALARM_BUZZ_L3_MS / 2; /* 上一声还没断就续上，听感连续 */
    } else if (level == 2) {
        on_ms = BHM_ALARM_BUZZ_L2_MS;
        gap_ms = BHM_ALARM_BUZZ_L2_GAP_MS;
    } else {
        on_ms = BHM_ALARM_BUZZ_L1_MS;
        gap_ms = BHM_ALARM_BUZZ_L1_GAP_MS;
    }
    bhm_buzzer_beep(on_ms);
    g_alarm_arm_at = now + osal_msecs_to_jiffies(gap_ms);
}
