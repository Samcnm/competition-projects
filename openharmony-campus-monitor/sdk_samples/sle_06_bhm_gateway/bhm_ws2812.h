#ifndef BHM_WS2812_H
#define BHM_WS2812_H

#include <stdint.h>

/*
 * EXB 板载 LED1 驱动。**LED1 是 WS2812B-V5 全彩灯珠，不是普通 LED。**
 *
 * 依据（FS-WS63-原理图V2.pdf 的 EXB 页，2026-11-09 逐线复核）：
 *   LED1 位号下挂的器件型号就是 WS2812B-V5/W（5050 封装），四个脚
 *   VDD(1)/DO(2)/GND(3)/DIN(4)，DO 悬空。VDD 接 USB_5V，DIN 串 R8(100Ω)。
 *   数据链：HI3863 IO10 → J3-8/J4-8 → 网 LED_PWM_M → J8-2
 *          →[J8 跳线 2-3]→ 网 LED_PWM → J5-2
 *          →[J5 跳线 2-1]→ 网 LED_ID_1 → R8 → LED1.DIN
 *
 * 所以"把 IO10 拉高"是点不亮它的——WS2812B 是单总线数字器件，
 * 必须按 ~800kHz 的时序逐位送入 24 位 GRB 数据。这也解释了
 * 2026-11-06 那版"报警同步 EXB 板 LED1"为什么上板不亮：引脚选对了，
 * 驱动方式错了。
 *
 * 两处跳线帽（PZ254V-11-03P，三针）必须短接：
 *   J8 2-3（标"RGB灯开关"）、J5 1-2（标"RGB灯-灯带切换"）。
 * 少一个，数据线就到不了板载灯珠，固件再对也不亮。
 */

/* 数据脚 IO10。原理图核对见文件头。 */
#ifndef BHM_WS2812_PIN
#define BHM_WS2812_PIN 10
#endif

/* 上电自检用的颜色。跳线和时序只要有一处对，就会看到红绿蓝三闪。 */
void bhm_ws2812_init(void);

/* 设成某个颜色。会阻塞约 31us（24 位 × 1.3us），内部关中断保证时序。
 * 颜色没变时不重复发送，所以可以每个主循环节拍无脑调用。 */
void bhm_ws2812_set(uint8_t r, uint8_t g, uint8_t b);

/* 按告警档位上色：0 灭 / 1 绿 / 2 黄 / 3 红。
 * 节点和网关都用这一份，现场的灯语才不会一边一个样。 */
void bhm_ws2812_set_level(uint8_t level);

/* 启动自检：红→绿→蓝→灭，每色 250ms。会阻塞约 1s，只能在启动时调。 */
void bhm_ws2812_selftest(void);

/* 驱动是否可用（校准或引脚配置失败时为 0） */
int bhm_ws2812_ready(void);

#endif