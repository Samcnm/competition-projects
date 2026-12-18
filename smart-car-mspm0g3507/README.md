# MSPM0G3507 车载平衡滚球运动控制系统

基于 MSPM0G3507 的车载平衡滚球运动控制系统。项目由 MSPM0G3507 负责底盘运动、循迹、舵机闭环控制、按键和 OLED 显示；K230D 视觉模块负责识别钢球位置，并通过 UART 将钢球坐标发送给主控。

## 项目功能

- 八路灰度传感器循迹。
- 左右电机 PWM 调速和方向控制。
- 编码器计数、距离估算和速度检测。
- 舵机 PWM 控制平衡板姿态。
- K230D 视觉钢球检测与 UART 坐标通信。
- 钢球位置 PD 闭环控制。
- OLED 显示任务状态、钢球位置和循迹信息。
- PA18 任务选择、PA17 启动和长按停止。
- TB6612 电机驱动待机控制和安全停车。

## 任务说明

| 任务 | 主要功能 |
| --- | --- |
| TASK1 | 沿黑线行驶一圈，在 A 点停车 |
| TASK2 | 钢球先到 `+50 mm`，再到 `-50 mm` 并稳定 |
| TASK3 | 携带钢球沿路线行驶至 B 点，限时约 `8 s` |
| TASK4 | 携带钢球循迹一圈，在 A 点停车并保持钢球接近中心 |
| TASK5 | 携带钢球循迹一圈，在 A 点停车并保持任务目标位置 |

任务按键：

- `PA18` 短按：在 TASK1 到 TASK5 之间切换。
- `PA17` 短按：启动当前任务。
- `PA17` 长按约 `800 ms`：停止当前任务。

## 目录结构

```text
Smart_Car_project/
├── E12_smart_car_project/
│   ├── mdk/
│   │   ├── SeekFree_MSPM0G3507_Device_Library.uvprojx
│   │   └── Objects/                         # Keil 编译输出
│   ├── user/
│   │   ├── inc/                             # 头文件
│   │   └── src/                             # 主程序和驱动源码
│   └── code/                                # 其他项目说明文件
├── libraries/                               # MSPM0G3507 SDK 和第三方库
└── README.md
```

## 关键源文件

| 文件 | 作用 |
| --- | --- |
| `E12_smart_car_project/user/src/main.c` | 主循环、任务状态机、循迹和钢球 PD 控制 |
| `E12_smart_car_project/user/src/bsp_motor.c` | TB6612 电机方向、PWM 和安全停车 |
| `E12_smart_car_project/user/src/bsp_encoder.c` | 左右编码器计数 |
| `E12_smart_car_project/user/src/bsp_gray.c` | 灰度传感器读取和黑线误差计算 |
| `E12_smart_car_project/user/src/bsp_servo.c` | 舵机 50 Hz PWM 输出 |
| `E12_smart_car_project/user/src/bsp_vision_uart.c` | 视觉 UART 帧接收、校验和解析 |
| `E12_smart_car_project/user/src/bsp_oled_i2c.c` | OLED I2C 初始化和数据显示 |

## 主要控制参数

参数集中在 `user/src/main.c` 文件开头，修改后需要重新编译：

```c
#define TASK2_BASE_LEFT_PWM        (8000)
#define TASK2_BASE_RIGHT_PWM       (8200)
#define TASK3_BASE_LEFT_PWM        (6000)
#define TASK3_BASE_RIGHT_PWM       (6200)
#define TASK4_BASE_LEFT_PWM        (6000)
#define TASK4_BASE_RIGHT_PWM       (6200)
#define TASK2_TURN_PWM_PER_ERROR   (90)

#define VISION_SERVO_KP_NUM        (10)
#define VISION_SERVO_KD_NUM        (4)
#define VISION_SERVO_MAX_CORRECTION_US (650)
#define VISION_SERVO_FINE_KP_NUM  (8)
#define VISION_SERVO_FINE_MAX_CORRECTION_US (250)
```

钢球横向坐标以毫米表示：右侧为正值，左侧为负值，中心约为 `0 mm`。舵机水平位置默认脉宽为 `1500 us`。

## 主要硬件接口

当前源码中的接口定义如下，实际接线变更时请同步修改驱动文件：

| 模块 | MSPM0G3507 接口 |
| --- | --- |
| 任务启动键 | `PA17` |
| 任务选择键 | `PA18` |
| 舵机 PWM | `PA27`，50 Hz |
| 电机左 PWM | `PA12` |
| 电机右 PWM | `PA13` |
| TB6612 STBY | `PB24` |
| OLED I2C | `PB2/PB3`，常用地址 `0x3C` |
| 视觉 UART | 由 `bsp_vision_uart.c` 配置 |

电机驱动使用 TB6612。`motor_stop()` 会关闭左右 PWM、清除方向信号并拉低 `STBY`，用于任务完成和异常停车。

## 编译与烧录

### 环境要求

- Keil MDK，能够识别 `.uvprojx` 工程。
- MSPM0G3507 对应设备支持包。
- 调试器或下载器。
- K230D 视觉模块及其对应固件（视觉代码不包含在本仓库内）。

### 编译步骤

1. 使用 Keil 打开：

   ```text
   E12_smart_car_project/mdk/SeekFree_MSPM0G3507_Device_Library.uvprojx
   ```

2. 选择正确的目标芯片和下载器。
3. 执行 `Build` 或 `Rebuild`。
4. 确认没有编译错误后下载到 MSPM0G3507。
5. 上电后观察串口日志，确认出现电机、编码器、OLED 和任务菜单初始化信息。

编译生成的文件通常位于：

```text
E12_smart_car_project/mdk/Objects/
```

## 联调顺序

建议按照以下顺序调试：

1. 断开车轮负载，确认电机方向和 PWM 输出。
2. 检查编码器正反转计数是否正确。
3. 检查灰度传感器黑线状态和循迹误差。
4. 检查 OLED 是否显示并确认 I2C 地址。
5. 单独测试舵机水平位置和左右转动方向。
6. 启动 K230D，确认串口持续发送有效钢球坐标。
7. 先测试 TASK1，再测试 TASK2 的静态钢球闭环。
8. 最后测试 TASK3、TASK4 和 TASK5。

## 常见问题

### 按键没有反应

确认按键为低电平有效，PA17 和 PA18 接线正确，并且程序已经进入任务菜单主循环。PA18 只能在任务处于准备状态时切换任务。

### OLED 不亮

检查 OLED 电源、共地、SDA/SCL 接线和 `0x3C` 地址。串口应能看到 OLED 初始化结果。

### 舵机不动

确认舵机电源足够、信号线接到 PA27、与 MSP 共地，并检查 `1500 us` 水平位置是否正确。舵机电源不要直接由 MSPM0G3507 的 IO 口提供。

### 视觉坐标无效

检查 K230D 是否正常运行、UART TX/RX 是否交叉连接、波特率是否一致，以及两端是否共地。视觉数据必须使用项目约定的帧格式和校验方式。

### 任务提前停止

查看串口中的 `state`、`d`、`valid`、`x` 和灰度传感器状态。优先确认灰度传感器没有丢线、编码器计数方向正确、视觉数据没有持续失效。

## GitHub 上传

在仓库根目录执行：

```powershell
cd "D:\my_embedded_project\Smart_Car_project"
git init
git branch -M main
git add .
git commit -m "Initial commit"
git remote add origin https://github.com/<username>/<repository>.git
git push -u origin main
```

建议不要上传个人密钥、下载器配置中的隐私信息和无关的临时文件。Keil 的 `Objects/`、`Listings/` 等编译输出可以通过 `.gitignore` 排除；如果需要共享 HEX 文件，可以单独发布为 GitHub Release 附件。

## 当前状态

- MSPM0G3507 主控工程已包含任务菜单、循迹、电机、编码器、舵机、OLED 和视觉 UART 相关代码。
- K230D 视觉识别程序需要单独部署到 K230D，并通过 UART 与 MSPM0G3507 联调。
- 具体比赛参数应以现场赛道、传感器安装位置和实测结果为准。
