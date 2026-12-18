# Competition Projects · 嵌入式与物联网竞赛项目集

**作者**：宋和钰

本仓库整理收录了三个嵌入式、物联网与智能硬件方向的核心竞赛项目源码，涵盖 **OpenHarmony / 星闪 SLE / 华为云 IoTDA / K230D 端侧视觉 / MSPM0G3507 闭环控制 / ArkTS 移动端与 Node.js 后端** 等软硬件全栈开发内容。

## 项目总览

| 项目目录 | 项目名称 | 核心硬件与技术栈 | 核心功能 | 详细文档 |
| --- | --- | --- | --- | --- |
| [`smart-desk/`](./smart-desk/) | **星砚智能书桌**（嵌入式竞赛） | RK2206 (OpenHarmony)、K230D 视觉、ESP8266 图传、华为云 IoTDA (MQTT)、OpenHarmony ArkTS 应用、Node.js/Express 后端 | 多传感器环境感知、视觉坐姿与专注分析、桌面设备联动控制、云端远程管理与 AI 学习报告 | [README.md](./smart-desk/README.md) |
| [`openharmony-campus-monitor/`](./openharmony-campus-monitor/) | **校园建筑健康状态监测与预警系统**（开源鸿蒙竞赛） | WS63 (星闪 SLE + Wi-Fi + MQTT/TLS)、K230D 裂缝检测、华为云 IoTDA、MPU6050 / VL53L1X / AHT20 / MQ-2 | 端（3 节点）—边（星闪网关）—云（IoTDA）协同监测，实现倾角/振动/裂缝/温湿度烟雾采集与多级阈值告警 | [BUILD.md](./openharmony-campus-monitor/BUILD.md) |
| [`smart-car-mspm0g3507/`](./smart-car-mspm0g3507/) | **车载平衡滚球运动控制系统**（电子设计竞赛） | TI MSPM0G3507、K230D 视觉定位、八路灰度循迹、TB6612 电机驱动、编码器、舵机 PD 闭环、OLED | 八路灰度循迹与多任务状态机（TASK1–TASK5），结合 K230D 视觉钢球定位实现舵机平衡板 PD 闭环稳球控制 | [README.md](./smart-car-mspm0g3507/README.md) |

---

## 各项目简介

### 1. 星砚智能书桌 ([`smart-desk/`](./smart-desk/))
面向学习与办公场景的 OpenHarmony 智能书桌软硬件协同系统：
- **固件端** (`iot_smart_desk_project/`)：RK2206 运行 OpenHarmony 固件，集成 SHT30、BH1750、VL53L1X、MQ-2 传感器与灯光/风扇/升降电机/蜂鸣器/RGB 执行器，通过 UART2 接收 K230D 视觉 JSON 数据并经 MQTT 接入华为云 IoTDA。
- **视觉图传** (`K230D_ESP8266wifi图传/`)：K230D 端侧姿态/专注分析与远程图传监控脚本。
- **移动端与后端** (`smartdeskAPP/`)：OpenHarmony ArkTS 移动端应用与 Node.js Express 后端服务，提供设备远程控制、番茄钟、学习报告及 AI 学习建议。
  > 提示：运行后端前，请先复制 `smart-desk/smartdeskAPP/backend/.env.example` 为 `.env` 并填入对应配置。

### 2. 校园建筑健康状态监测与预警系统 ([`openharmony-campus-monitor/`](./openharmony-campus-monitor/))
基于海思 WS63 与星闪（SLE）的端—边—云校园建筑健康监测系统：
- **网关端** (`sdk_samples/sle_06_bhm_gateway/`)：作为 SLE Server 汇聚多节点数据，通过 Wi-Fi + MQTT/TLS (8883) 上报华为云 IoTDA，内置告警状态机、蜂鸣器/WS2812 声光提示与 OLED 界面。
- **节点端** (`sdk_samples/sle_07_bhm_node/`)：同一套源码通过 `BHM_NODE_ID` 宏区分 3 类监测节点（倾角+振动节点、裂缝+振动节点、温湿度+烟雾+光照环境节点）。
- **视觉与工具** (`k230d/`、`build/`、`tools/`)：K230D 裂缝宽度识别脚本、固件编译烧录脚本及辅助工具。

### 3. MSPM0G3507 车载平衡滚球运动控制系统 ([`smart-car-mspm0g3507/`](./smart-car-mspm0g3507/))
基于 TI MSPM0G3507 与 K230D 视觉模块的电赛综合运动控制小车：
- **主控与闭环** (`E12_smart_car_project/user/`)：实现八路灰度循迹、编码器测速与测距、TB6612 双电机 PWM 驱动，以及基于 K230D 钢球坐标的舵机平衡板 PD 闭环控制。
- **任务系统**：支持按键切换并执行 TASK1–TASK5 循迹与稳球任务，OLED 实时显示任务状态与钢球坐标。