#ifndef BHM_GW_UI_H
#define BHM_GW_UI_H

#include <stdint.h>
#include "bhm_alarm.h"
#include "bhm_buzzer.h"

/*
 * 网关本地人机界面：SSD1306 状态屏 + 板载蜂鸣器。
 *
 * 和节点端的对应物（bhm_node.c 里的 bhm_oled_update / bhm_alarm_buzzer_poll）
 * 分工不同：节点显示自己的传感器读数，网关显示"每个节点连上来没有、谁在告警"。
 * 蜂鸣器参数两边完全一致，同一份 BHM_ALARM_BUZZ_L* 宏，现场听起来是一个节奏。
 *
 * 两页显示，自动切换：
 *   连接页（默认）  每个节点一行：状态 + 硬件形态
 *   告警页          有节点超阈或掉线时整屏换成最高优先级的那一条，恢复后自动回连接页
 *
 * 优先级（用户要求"有冲突就按优先级来"）：
 *   1. 档位高的优先，离线算 L3（节点死了比任何传感器超阈都严重，此时完全失控）
 *   2. 档位相同按 node_id 升序，编号小的先处理，现场好找
 *   3. 节点离线时它的传感器档位不参与排序——读数已经停了，拿着旧档位一直报没意义
 */

/* OLED 只有 4 行，第 0 行是表头，剩下放节点 */
#define BHM_GW_UI_LIST_ROWS 3

/* 屏幕一行最多多少字节。中文 UTF-8 一个字 3 字节，8 个汉字加标点就 24 字节左右 */
#define BHM_GW_UI_LINE_MAX 28

/* 掉线也驱动蜂鸣器。想只让传感器超阈响就把这个改成 0 */
#ifndef BHM_GW_UI_BUZZ_ON_OFFLINE
#define BHM_GW_UI_BUZZ_ON_OFFLINE 1
#endif

/*
 * 初始化。I2C 总线、OLED、蜂鸣器都在这里拉起来。
 * OLED 不在位上只打日志、把显示关掉，蜂鸣器和告警判定照常工作——
 * 屏幕是 nice to have，不能因为它把预警拖死。
 * 返回 0 表示至少蜂鸣器可用。
 */
int bhm_gw_ui_init(void);

/*
 * 记下某个节点最近一次阈值判定结果。由 SLE 回调线程在解出遥测帧后调用。
 * 只做一次结构体拷贝，不碰硬件、不加锁，和旁边 bhm_mqtt_publish_telemetry 同等安全。
 */
void bhm_gw_ui_note_alarm(uint8_t node_id, const bhm_alarm_result_t *res);

/*
 * 主循环里按 200ms 调一次：刷屏（只在内容变了才写 I2C）+ 驱动蜂鸣器节奏。
 * 必须在 bhm_node_poll_timeout 之后调，这样同一轮里刚判的掉线当期就能反映到屏上。
 */
void bhm_gw_ui_poll(void);

#endif
