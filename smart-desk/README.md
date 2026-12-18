# 星砚智能书桌

一个基于 OpenHarmony 的智能书桌系统，融合环境感知、坐姿与专注状态分析、设备联动、华为云 IoTDA、K230D 视觉处理和移动端管理能力。

项目面向学习与办公场景，围绕“感知环境 - 分析状态 - 自动控制 - 数据反馈”构建完整的软硬件协同系统。

## 项目亮点

- **多传感器环境感知**：采集温度、湿度、光照、烟雾等环境数据。
- **桌面设备联动**：支持灯光、升降电机、风扇、蜂鸣器和 RGB 灯等设备控制。
- **视觉辅助分析**：通过 K230D 接收视觉侧的人员存在、姿态、头部角度和专注相关数据。
- **云端物联接入**：基于 MQTT 接入华为云 IoTDA，实现设备属性上报和云端指令下发。
- **OpenHarmony 移动端**：提供设备状态查看、远程控制、番茄钟、学习报告和设置等功能。
- **AI 学习分析**：根据专注度、坐姿、低头时长和久坐情况生成学习建议；可选接入通义千问 DashScope。
- **安全配置管理**：密钥和设备凭据使用本地配置文件保存，示例配置文件不包含真实信息。

## 系统架构

```mermaid
flowchart LR
    S[传感器与执行器] --> R[RK2206 OpenHarmony 固件]
    K[K230D 视觉处理器] <-->|UART2 / JSON| R
    R <-->|MQTT| H[华为云 IoTDA]
    A[OpenHarmony 应用] -->|HTTPS| B[Node.js 后端]
    A <-->|HTTPS| H
    B --> W[和风天气 API]
    B --> Q[DashScope API]
    B --> D[(本地学习数据)]
```

## 硬件组成

| 模块 | 作用 |
| --- | --- |
| RK2206 开发板 | 运行 OpenHarmony 固件，负责传感器采集、设备控制和云端通信 |
| K230D | 运行视觉处理程序，向 RK2206 发送视觉分析结果 |
| SHT30 | 温度、湿度检测 |
| BH1750 | 光照强度检测 |
| VL53L1X | 距离检测，可用于桌面或坐姿辅助判断 |
| MQ-2 | 烟雾或可燃气体变化检测 |
| LCD | 显示环境数据、设备状态和网络状态 |
| 升降电机、灯光、风扇、蜂鸣器、RGB 灯 | 执行控制和提醒 |

## 功能模块

### 固件端

目录：`iot_smart_desk_project/`

- 传感器驱动：SHT30、BH1750、VL53L1X、MQ-2
- 设备驱动：灯光、升降电机、风扇、蜂鸣器、RGB 灯和 LCD
- 事件驱动：按键事件、IoT 云端指令、K230D 视觉指令
- 云端通信：Wi-Fi、MQTT、设备属性上报和命令响应
- K230D 通信：UART2，115200 8N1，使用按行分隔的 JSON 数据

### OpenHarmony 应用端

目录：`smartdeskAPP/`

- 手机号验证码登录和 Token 会话管理
- 设备实时状态和环境数据展示
- 灯光、风扇、升降电机等设备远程控制
- 专注模式和番茄钟
- 学习数据、坐姿状态和专注趋势报告
- 久坐、低头和光照不足等状态提醒
- 天气信息展示
- AI 学习报告和个性化建议

### Node.js 后端

目录：`smartdeskAPP/backend/`

- Express API 服务
- JWT 登录鉴权
- 阿里云号码认证与短信验证码，可切换为本地模拟验证码
- 和风天气 API 转发
- 学习历史数据保存
- DashScope AI 分析，可在未配置 Key 时回退到本地规则分析

## 目录结构

```text
.
├── iot_smart_desk_project/       # RK2206 / OpenHarmony 固件
│   ├── include/                  # 驱动和业务头文件
│   ├── src/                      # 传感器、设备、IoT 和业务实现
│   ├── K230D_drive/              # K230D 侧视觉处理程序
│   ├── I2C/                      # STM32 I2C 外设工程
│   ├── BUILD.gn                  # OpenHarmony 构建配置
│   └── iot_smart_desk_example.c  # 固件示例入口
├── smartdeskAPP/                 # OpenHarmony 应用工程
│   ├── entry/                    # ArkTS 页面、服务和资源
│   ├── backend/                  # Node.js 后端
│   ├── AppScope/                 # 应用级配置和资源
│   └── start-backend.bat         # Windows 后端启动脚本
├── .gitignore                    # 敏感配置和构建产物忽略规则
└── README.md                     # 项目说明
```

## 环境要求

- Git
- DevEco Studio 和对应 OpenHarmony SDK
- Node.js 18 或更高版本
- RK2206 OpenHarmony 开发环境
- K230D 开发工具或 CanMV IDE（如需运行视觉端程序）
- 华为云 IoTDA 设备与产品配置（如需使用云端通信）

## 配置项目

### 1. 固件端 IoTDA 配置

复制示例配置文件：

```powershell
Copy-Item `
  iot_smart_desk_project\include\iot_config.example.h `
  iot_smart_desk_project\include\iot_config.h
```

编辑 `iot_smart_desk_project/include/iot_config.h`，填写自己的 IoTDA 主机地址、客户端 ID、设备 ID 和 MQTT 密码。该文件已被 `.gitignore` 忽略，不应提交到仓库。

### 2. 应用端 IoTDA 配置

复制示例配置文件：

```powershell
Copy-Item `
  smartdeskAPP\entry\src\main\ets\service\IotdaConfig.example.ets `
  smartdeskAPP\entry\src\main\ets\service\IotdaConfig.ets
```

编辑 `IotdaConfig.ets`，填写 IoTDA 地址、项目 ID、设备 ID 和 IAM 信息。

> 当前示例应用会直接调用华为云 IAM 和 IoTDA 接口。正式部署时，建议将 IAM 凭据放到后端，由后端代理设备接口，避免在客户端保存高权限账号信息。

### 3. 后端配置

```powershell
Set-Location smartdeskAPP\backend
Copy-Item .env.example .env
npm install
```

编辑 `.env`：

```dotenv
PORT=3000
JWT_SECRET=replace_with_a_long_random_string
QWEATHER_API_KEY=your_qweather_api_key
DASHSCOPE_API_KEY=your_dashscope_api_key
```

如需真实短信登录，再填写阿里云号码认证相关配置。未配置阿里云短信时，后端使用模拟验证码 `123456`，适合本地调试。

启动后端：

```powershell
npm start
```

服务默认运行在 `http://localhost:3000`。

### 4. 配置应用访问后端的地址

编辑 `smartdeskAPP/entry/src/main/ets/utils/Config.ets` 中的 `API_BASE_URL`：

| 运行环境 | 地址示例 |
| --- | --- |
| 模拟器 | `http://10.0.2.2:3000` |
| Previewer | `http://localhost:3000` |
| 真机 | `http://电脑局域网IP:3000` |

手机和电脑处于同一局域网时，真机不能使用 `localhost`，需要填写电脑的局域网 IP，并确保防火墙允许 3000 端口访问。

## 编译与运行

### OpenHarmony 应用

1. 使用 DevEco Studio 打开 `smartdeskAPP/`。
2. 等待依赖同步完成。
3. 完成 `IotdaConfig.ets` 和 `Config.ets` 配置。
4. 启动 `smartdeskAPP/backend/` 后端服务。
5. 连接模拟器或真机，选择 `entry` 模块进行构建和运行。

### RK2206 固件

`iot_smart_desk_project/` 是可集成到 OpenHarmony RK2206 工程中的静态库模块。编译时需要：

1. 将项目放入对应的 OpenHarmony/RK2206 源码树。
2. 在产品构建配置中加入 `iot_smart_desk_example` 目标。
3. 根据开发环境将该静态库加入 RK2206 的链接配置。
4. 配置 Wi-Fi、IoTDA 凭据和硬件引脚后进行编译烧录。
5. 通过串口查看传感器数据、MQTT 连接状态和设备控制日志。

具体构建入口取决于所使用的 OpenHarmony 源码版本和开发板 SDK，核心构建配置可参考 `iot_smart_desk_project/BUILD.gn`。

## UART JSON 协议

RK2206 与 K230D 之间使用 UART2 进行通信，默认参数为 115200、8 数据位、无校验、1 停止位。

RK2206 向 K230D 发送传感器数据：

```json
{"type":"sensor","temp":25.5,"humi":60.2,"lum":1234.5,"light":0,"lift":0}
```

K230D 可向 RK2206 发送控制指令：

```json
{"type":"cmd","cmd":"light_on"}
{"type":"cmd","cmd":"light_off"}
{"type":"cmd","cmd":"lift_up"}
{"type":"cmd","cmd":"lift_down"}
{"type":"cmd","cmd":"lift_stop"}
```

控制完成后返回确认消息：

```json
{"type":"ack","cmd":"light_on","result":"ok"}
```

## 安全说明

以下文件只允许保存在本地，不要提交到 GitHub：

- `.env`
- `iot_config.h`
- `IotdaConfig.ets`
- 各类访问密钥、密码、Token 和设备凭据

仓库提供了对应的 `.example` 示例配置。若真实密钥曾经被提交、截图或发送到公开平台，应立即在华为云、阿里云、通义千问和和风天气控制台重置相关凭据。

## 项目状态

当前版本已完成智能书桌的核心硬件控制、云端通信、OpenHarmony 应用界面和学习分析功能，适合作为课程设计、嵌入式实践和 OpenHarmony 物联网项目的基础版本继续迭代。

后续可以继续完善：

- 将高权限 IoTDA 鉴权迁移到后端
- 增加设备离线重连和异常状态提示
- 完善 K230D 视觉模型与数据标定
- 增加自动升降、自动补光和更多场景模式
- 增加单元测试、接口文档和部署脚本

## 作者

宋和钰

个人方向：嵌入式系统、OpenHarmony、AI边缘智能。

## License

本仓库部分固件文件保留原始上游许可证声明；仓库中的第三方 SDK、驱动和资源文件请按照各自目录或原项目的许可证使用。新增代码的许可证策略可在项目继续公开发布前统一补充。
