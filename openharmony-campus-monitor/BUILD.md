# 赛题三 · 校园建筑健康状态监测与预警系统 — 源码交接

端（3 个 WS63 节点）— 边（WS63 网关，星闪 SLE + WiFi + MQTT/TLS）— 云（华为云 IoTDA）。

本包只含**本项目自己写的代码**，即 Farsight 样例目录下新增的两个样例。
不包含 SDK、不包含其它 60 多个官方样例。

---

## 一、包里有什么

```
bhm_source/
├── sle_06_bhm_gateway/     跑在网关板：SLE server + WiFi STA + MQTT/TLS + 阈值告警 FSM + OLED
├── sle_07_bhm_node/        跑在节点板：SLE client + 传感器 + 蜂鸣器 + OLED
├── Kconfig_additions.txt    Farsight/Kconfig 里要加的两个 config 块（原文照抄）
└── BUILD.md                本文件
```

## 二、放回 SDK 的位置

两个目录必须保持**同级**，节点端是靠相对路径引用网关目录里的公共文件的：

```
<c:/w>/src/application/samples/Farsight/sle_06_bhm_gateway/
<c:/w>/src/application/samples/Farsight/sle_07_bhm_node/
```

`sle_07_bhm_node/bhm_node.c`、`callbacks.c`、`bhm_node.h` 里都有
`#include "../sle_06_bhm_gateway/xxx.h"`，节点 `CMakeLists.txt` 也直接编
`../sle_06_bhm_gateway/` 下的 `bhm_protocol.c`、`bhm_alarm.c`、`bhm_buzzer.c`。
**目录层级一动就编不过。**

## 三、Kconfig 要加的两块

把 `Kconfig_additions.txt` 的内容追加到
`application/samples/Farsight/Kconfig` 末尾（或任意 config 段内），
否则 menuconfig 里看不到这两个样例、编不出来。

两个样例都注册 `app_run()`，**互斥**，同一时刻只能开一个：
开网关时关掉 STA 样例，开节点时关掉网关样例。

## 四、怎么编

```bash
cd /c/w/src
rm -rf output/ws63/acore/ws63-liteos-app        # 每次切配置都必须删，SDK 头文件依赖追踪是坏的
python build.py ws63-liteos-app
```

产物：`output/ws63/fwpkg/ws63-liteos-app/ws63-liteos-app_all.fwpkg`

**编译 PATH 三件套**（ ninja + riscv32 交叉工具链）：

```bash
export PATH="/c/HiSpark Studio/tools/Windows/ninja:/c/HiSpark Studio/tools/Windows/cc_riscv32_win_env:$PATH"
```

编译选项是 `-std=gnu99 -Wall -Werror -Wextra`，**未使用的函数形参、未使用的 static 函数都是致命错误**。

## 五、三块节点板的区别只有一个宏

`sle_07_bhm_node/bhm_node.h`：

```c
#define BHM_NODE_ID   1     /* 1 / 2 / 3，每块板唯一 */
```

`BHM_HW_NUM` 由它派生，`bhm_node.c` 里靠 `#if BHM_HW_NUM == 2 / == 3 / #else`（= HW1）
分成三条硬件分支。**同一个源码树，改这一个数字就编出不同节点的固件。**

| BHM_NODE_ID | 传感器 | OLED |
|---|---|---|
| 1 | MPU6050 倾角/加速度（I2C1）+ SW-420 振动（GPIO_13） | 有（选配，EXB LCD1 座） |
| 2 | VL53L1X 激光测距裂缝（I2C1，0x29）+ SW-420 振动（GPIO_13） | 有 |
| 3 | AHT20 温湿度 + MQ-2 烟雾 + PIR + GL5516 光照 | 有 |

> 节点3 **没有** MPU6050、没有 SW-420（2026-11-06 按用户确认删除）。倾角和振动是
> 节点1（`BHM_HW_TILT_VIB`）的活，裂缝是节点2（`BHM_HW_CRACK`）的活，环境节点只出
> 温度/湿度/烟雾/光照。删之前的依据：所有节点3 抓包的开机 banner 里从来没有
> `mpu6050 init` 和 `vib gpio13` 两行，每一帧 tilt/vib 都是 0——板上根本没焊。

> **K230D 已改成独立运行、不再接节点2**（2026-11-06 用户拍板）。节点2 的裂缝
> 只剩 VL53L1X 一条来源，写进 `crack_width2`。K230D 那套 UART2 链路代码
> （`hal_bsp_k230d_uart.c`）还留着但不再出数，`link/crack/rx/bad` 恒 0 是正常现象。

**编完必须把 `BHM_NODE_ID` 改回原值。** 留着 2、旁边放着 node1 的包，
下一次就会烧错板子而且很难发现（三个节点的分支字符串互斥）。

## 六、公共文件：改一处必须重编全部四个包

`bhm_protocol.c` / `bhm_alarm.c` / `bhm_buzzer.c` / `bhm_ws2812.c` 存在**网关目录**，
两端编的是**同一个文件**。这是故意的——协议 CRC、阈值 FSM、蜂鸣器节奏、告警灯配色
在节点和网关上逐字节一致，不可能出现「节点认为超阈、网关认为没超」或者
「节点亮红灯、网关亮绿灯」。

代价：**改这四个文件里的任何一个，网关 + 3 个节点必须同轮全部重编重烧。**

另外 `bhm_node.c` 虽然只有节点编，但**三个节点编的是同一份**，
所以改它也要把 3 个节点的包全部重出（`build_alarm.sh` 之后补一次
`build_node.sh 2`，否则桌面上 node2 的包就和源码脱节了）。
`bhm_gateway.c` / `bhm_gw_ui.c` / `bhm_mqtt.c` / `bhm_node_mgr.c` 只影响网关。

只改某一个节点独有的驱动（`hal_bsp_aht20.c`、`hal_bsp_mpu6050.c`、
`hal_bsp_vl53l1x.c` 等）时只需重编那一个节点。

## 七、协议

帧格式（两个方向同形）：

```
+------+-----+---------+------+-----+-----------------+------+
| SOF  | VER | NODE_ID | TYPE | LEN | PAYLOAD[LEN]    | CRC8 |
| 0xAA | 0x01|         |      |     |                 |      |
+------+-----+---------+------+-----+-----------------+------+
 \---------- 5 字节帧头 ----------/       \-- 1 字节尾 --/
```

常量在 `bhm_protocol.h`：`BHM_FRAME_HDR_LEN 5`、`BHM_FRAME_TAIL_LEN 1`、
`BHM_PAYLOAD_MAX 64`、`BHM_FRAME_MAX_LEN 70`。帧内偏移 `BHM_OFF_VER=1`、
`BHM_OFF_NODE_ID=2`、`BHM_OFF_TYPE=3`、`BHM_OFF_LEN=4`。

- CRC-8/SMBUS，poly `0x07`，init `0x00`，**覆盖 VER..PAYLOAD**
  （`bhm_protocol.c` 里 `bhm_crc8(&out[BHM_OFF_VER], total - 2)`，
  即除 SOF 和 CRC 本身外的全部字节）
- **`LEN` 只数 PAYLOAD，不含 TYPE。** WS63 状态机在 LEN 之后读 `LEN+1` 字节，
  发 `LEN=4` 而不是 `3` 会让节点把 CRC 当载荷吃掉然后死等一个已经过去了的 CRC，
  一帧都过不去且没有任何报错
- `bhm_telemetry_t` **冻结在 19 字节**，遥测帧全长 = 5 + 19 + 1 = 24 字节。
  只往 `bhm_alarm_type_t` 和 `flags` 位定义里追加，
  不动结构体布局、帧长、CRC 输入 —— 这样旧固件和新固件能混跑
- K230D → 节点：`5A A5 03 01 <lo> <hi> <valid> <crc>`，宽度 uint16 小端，单位 0.01mm
  （**K230D 已独立运行、不再接节点2**，这段只作历史记录）
- 节点 → K230D：`5A A5 00 81 <crc>`，每收到一帧回一个 ACK

## 八、阈值告警

两端都跑同一个 `bhm_alarm.c` 的 FSM，但**各驱动不同输出，谁也不越界**
（否则同一次物理事件会在平台上出现两条告警）：

| | 驱动 |
|---|---|
| 节点 | 蜂鸣器 + WS2812 告警灯 + OLED + `BHM_FLAG_ALARM` 标志位 |
| 网关 | 云端告警（MQTT `alarm` service）+ 节点掉线告警 + 自己的蜂鸣器/告警灯/OLED |

节点不发告警帧，所以同一次物理事件不会在平台上出现两条。网关自己的声光只反映
"它管辖的节点里最严重的那一个"，不是它自己有传感器。滞环取触发值的 80%，
去抖 2000ms、清抖 3000ms。

**节点掉线现在是真能报出来的。** 拔电/走远时 SLE 链路先断，`bhm_node_unlink`
当场清槽位，等不到 15s 遥测超时，所以节点管理器额外按 `node_id` 记了一份
"曾经注册过 + 硬件形态"（`g_seen`/`g_seen_hw`）。链路断了但历史上注册过的
`node_id`，`bhm_node_info_of` 一律按 `BHM_NODE_OFFLINE` 报，屏上判 L3、
蜂鸣器响、云端收 `BHM_ALARM_NODE_OFF`。从没注册过的 id 仍然是 IDLE，
网关一上电不会冲所有人报 L3。

通道分三类：模拟量（比大小 + 滞环）、开关量（按时长，如 MQ-2）、
**脉冲开关量**（SW-420，静默时活跃量衰减而不是清零）。

**SW-420 的 200ms 是采样粒度，不是灵敏度旋钮。** 振动开关导通窗口只有几十~几百毫秒，
按 1s 采样大概率整个漏过去，`vib raw` 永远是 0、一档都升不了——用户看到的就是
「太不容易触发」。阈值数字对此无效，只能加密采样。

## 八·五、EXB 板载 LED1 是 WS2812B（不是普通 LED）

**这是本项目最容易踩的一个硬件坑。** 原理图 EXB 页上 `LED1` 位号下挂的器件
型号就是 `WS2812B-V5/W`（5050 封装），四脚 VDD/DO/GND/DIN，DO 悬空。
它是单总线数字全彩灯珠，**必须按 ~800kHz 时序逐位送 24 位 GRB**，
静态 GPIO 拉高拉低它一个字节都不收。

2026-11-06 那版"报警同步 LED1"用 `uapi_gpio_set_val` 点灯，引脚（IO10）选对了、
驱动方式错了，上板就是不亮。2026-11-09 改成 `bhm_ws2812.{h,c}` 位翻驱动。

数据链（逐线核对过）：

```
HI3863 IO10 -> J3-8/J4-8 -> 网 LED_PWM_M -> J8-2
            ->[J8 跳线 2-3]-> 网 LED_PWM -> J5-2
            ->[J5 跳线 2-1]-> 网 LED_ID_1 -> R8(100Ω) -> LED1.DIN
```

**两处三针跳线帽（PZ254V-11-03P）必须短接：J8 的 2-3（标"RGB灯开关/控制"）、
J5 的 1-2（标"RGB灯-灯带切换"）。少一个，数据线就到不了板载灯珠。**

驱动要点：

- 时序不写死。WS63 应用核频率随配置在 160/240MHz 之间变，写死常数换个配置就全错。
  启动时用 OS tick 标定"空转循环每微秒多少圈"，再换算成 0.35µs / 0.90µs。
- 寄存器直写，不走 `uapi_gpio_set_val`。那个接口每次调用要查表 + 判方向 + 开关中断，
  单次开销就接近一个位周期（1.25µs），一个位要两次，灯根本收不对。
- 24 位整段关中断（约 31µs）；只在颜色变化时发，不是每帧都发。
- 上电自检：红→绿→蓝→灭。跳线没插 / 时序偏 / 灯珠坏，三种情况一眼能分。
- 配色两端统一在 `bhm_ws2812_set_level()`：0 灭 / 1 绿 / 2 黄 / 3 红。

串口对应日志：`[bhm] ws2812 gpio10 ch:0 grp:0 bit:10 cal:NN it/us t0h:NN t1h:NN`。
`cal` 是标定出来的每微秒圈数（24MHz 约 8，240MHz 约 80）。

## 九、裂缝路线现状（重要，别再说"ToF 测不了"）

裂缝只由 **VL53L1X（I2C1，0x29）** 提供，写进 `crack_width2`。
**已上板证实：传感器平贴模型表面、镜头朝向实体材料时恒读 0mm 且状态有效（st=0），
这是正确读数不是故障** —— 缝闭合时距离就是 0。

VL53L1X 数据手册（DocID031281 Rev 3 §3.3）写明**最小量程 4 cm**，
Table 6/7/8 的测距误差是 ±20mm（暗场）/ ±25mm（环境光）。
本测点缝宽只有 0~20 mm，整个量程比传感器自身误差还小，
所以 ToF **只能测"缝开没开"，不能当绝对值**。

判据已按用户要求改成**「非零即报警」**：
`bhm_alarm.c` 节点2 表 `[2]` 的 CRACK_B = `BHM_CH_ANALOG(BHM_ALARM_CRACK, 1, 10, 0, 0)`，
即 enter[1]=10（1mm）→ 任意 mm≥1 升 L1；exit_[1]=8（0.8mm）→ 只有读数回落到 0 才退档。
**只给一档**（max_level=1）：细分档位分的是噪声不是缝宽。
`bhm_node.c` 在 `rng_st == 0` 时就置 `BHM_FLAG_CRACK_VALID`（**不要求 mm > 0**）。
故意**没有**加 `mm >= 40` 下限——本测点整个量程就是 0~20mm，加上限通道永远不生效；
防误报靠 `BHM_ALARM_DEBOUNCE_MS`(2s) 去抖。

**旧结论已作废，别再引用**：2026-11-05 曾判定"流计数冻在 1、距离恒 0、
看形态是目标贴镜头或低于最小量程，属于光学问题，改固件改不动"——**这是错的**。
真正原因在 `hal_bsp_vl53l1x.c` 的 `vl_sensor_prep()`：旧代码把 VCSEL 周期值
写进了相位校准超时寄存器（0x005E/5F 写成 0x0FCC、0x0061/62 写成 0x0DF1），
而官方 `SetDistanceMode` 要写的 6 个寄存器一个都没碰。91 字节出厂配置里
这 6 个值本来就是对的，`vl_sensor_prep` 是在把写对的值改坏。
现已修至与 ST 官方 API 逐字节一致（91 字节配置数组、全部寄存器地址、
`status_rtn` 表、时序零差异）。

**单颗 VL53L1X 必须走 `vl53l1x_init_one(0x29)`。**
`vl53l1x_init2()` 的两个 xshut 参数同时当"按住复位"和"这颗要不要初始化"用，
都传 0xFF 会一颗都不初始化。

## 十、上云：单设备接入（2026-11-12 定稿）

**整套系统在华为云 IoTDA 上只有一台设备。** 不拆子设备、不做子设备管理、
不使用 node_id、不上报在线节点列表。三个节点的全部传感器数据和告警状态
都归属这一台设备，靠**属性名**区分来源。

上报方式只有一个主题：

```
$oc/devices/<设备ID>/sys/properties/report
```

历史上试过的子设备主题（`sys/gateway/sub_devices/nodeN/...`）已全部删除：
本设备在控制台是「直连设备」，订阅网关专属主题会被平台直接拒绝（rc=128），
`sub_devices/add` 永远没有回复。单设备方案反而更简单、更稳。

### 上报的属性（按各节点实际拥有的传感器裁剪）

| 节点 | 属性 | 说明 |
|---|---|---|
| node1 (TILT_VIB) | `tilt_pitch` `tilt_roll` `vibration` `vib_switch1` | 倾角 0.01°、加速度 mg、振动标志 |
| node2 (CRACK) | `crack_mm` `crack2_valid` `vib_switch2` | **只有一个**测距值，mm 两位小数 |
| node3 (ENVIRON) | `temperature` `humidity` `light` `smoke` | 温度/湿度/光照/烟雾 |
| 所有节点 | `buzzer` | 蜂鸣器当前状态 0/1 |
| 网关（每 5s） | `node_online_mask` | **节点在线位图**：bit0=节点1 bit1=节点2 bit2=节点3 |
| 未知/合成 | 全部字段 | 兜底，宁多带 0 也不漏数据 |

`node_online_mask` 由网关每 5 秒算一次（`bhm_node_online_mask()`，只有
"已注册且链路内有遥测"的 ONLINE 态置位），单独发一条只有它自己的小报文，
控制台漏建这个属性也只会丢那一条、不影响 uptime 和遥测。
平台上看数值：`7` = 三个全在线，`5` = 节点1+3 在线、节点2 掉了。

每个节点**只发自己有的量**：平台对没上报的属性保持原值，三份数据写同一个影子
也不会互相覆盖（早期每帧带全 12 个字段，node3 刚报的 27.2℃ 会被 node1 的
`temperature=0` 冲掉，现场看到的就是「有时候有数据、有时候是 0」）。

### 告警上报（alarm service）

`alarm_type` / `level` / `value`。**只在首次触发时上报一次**——判定前记下该节点
上一帧的档位，只有"从 0（正常）跳进告警"那一刻才发；持续超阈、甚至 L1 升 L2
都不再推，避免平台消息刷屏。恢复后再次触发会重新上报。

### 振动判定（节点1 / 节点2 的 SW-420）

外部中断捕获（上升沿），不进主循环轮询：

- 捕获到一次有效冲击：`vib_flag=1`，30 秒倒计时重置到当前时刻；
- 倒计时期间再来冲击：继续顺延 30 秒，`vib_flag` 保持 1；
- 30 秒内没有任何新冲击：`vib_flag=0`，振动告警解除；
- 中断里做 **10ms 防抖闭锁**，窗口内的重复边沿直接丢弃；
- `vib_flag` 的含义是「近 30 秒内出现过有效冲击」，**不是**「此刻正在振动」。

### 裂缝（节点2）

只上报一个值 `crack_mm`（mm，两位小数）加一个有效位 `crack2_valid`：
`crack2_valid=1` 是有效测距（0.00mm = 缝闭合），`0` 是传感器异常/断线/读数无效。
帧布局没动——有效位用的 `BHM_FLAG_CRACK2_VALID`(0x02) 原是"声控"位，
全项目从没置过，改名复用。

> **控制台物模型的硬约束（最要紧的一条）**：属性名没在 IoTDA 控制台定义，平台会
> **静默丢掉整条报文**，MQTT 侧连 ACK 都没有，板上日志一切正常。
> 当前必须存在：`temperature` `humidity` `light` `smoke` `tilt_pitch` `tilt_roll`
> `vibration` `vib_switch1` `vib_switch2` `crack_mm` `crack2_valid` `buzzer`
> （`alarm` service：`alarm_type` `level` `value`；`gateway` service：`uptime`）。
> 少任何一个 = 那个节点的遥测一起从平台上消失，比不加更糟。

## 十一、当前已知未了的事

- **WS2812 告警灯没上板验证过**（2026-11-09 新加）。时序是启动时自标定的，
  但第一次上板要看两件事：① 串口有没有 `[bhm] ws2812 gpio10 ... cal:NN`，
  ② 上电有没有红绿蓝三闪。不闪先查 J8(2-3)、J5(1-2) 两处跳线帽；
  颜色错乱但确实亮，说明 `cal` 数值离谱，把日志里的 cal 报回来即可调常数。
- **`tilt_roll` 2026-11-12 起才有真值**。以前去皮路径把 `out->roll` 写死成 0
  （只报"相对基准的总夹角"，塞在 pitch 里，为的是绕开 90° 后 atan2 绕象限）。
  云上一直显示 `tilt_roll = 0` 不是没上传，是驱动算出来就是 0。
  现在两轴各自去皮：`pitch = atan2(-ax,az) - 基准pitch`、`roll = atan2(ay,az) - 基准roll`，
  差值折回 ±180°。±30° 以内两轴都准；转过 90° 后数值会跳，但告警看
  max(|pitch|,|roll|)，大角度照样触发。
- **节点1 的 MPU6050 修完没复验**。根因是 PWR_MGMT_1 的 SLEEP 位从没被解开
  （指纹 `6B=40`，加速度寄存器一律读 0），`hal_bsp_mpu6050.c` 的 `mpu6050_init()`
  已把唤醒笔提到所有判定之前。2026-11-06 12:05 的 `node1_pose.txt` 是完整成功证据
  （水平 pitch 0~5、放倒 90° pitch 9000、告警 VIB L1→恢复→TILT L1→L2），
  但那次抓包在驱动定稿之前 4 分钟，**改完的固件没再上过板**。
- **节点2 尚未上板验证**：SW-420 通不通、VL53L1X 读数、`crack_width2` 都还没实测。
- 节点1 的 OLED（LCD1 座）未验证，`oled init:` 非 0 只代表座上没插屏，不是故障。
- 若以后要把裂缝转成真实缝宽：先把镜头**退后到离前面 ≥50mm**（垫高/套管/支架），
  再把 `bhm_alarm.c` 里 CRACK_B 的 enter 改回 300/1000/3000。
