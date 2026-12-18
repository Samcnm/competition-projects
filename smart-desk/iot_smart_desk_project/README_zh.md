# 通晓开发板物联网综合实验开发——物联网智能书桌

本例程演示如何在通晓开发板上基于华为云IOTDA平台实现物联网智能书桌应用案例。

## 实验设计

使用SHT30、BH1750传感器获取温度、湿度、光照强度，根据采集到的数据进行判断控制升降电机、RGB灯；LCD屏幕进行信息显示。通过UART2连接K230D AI协处理器，实现传感器数据上报和AI指令回传。

### 硬件设计

![](../../docs/figures/smart_home_hwiot/bh1750原理图.jpg)

![](../../docs/figures/smart_home_hwiot/sht30原理图.jpg)

![](../../docs/figures/smart_home_hwiot/电机原理图.jpg)

![](../../docs/figures/smart_home_hwiot/rgb原理图.jpg)

![](../../docs/figures/smart_home_hwiot/液晶屏原理图.jpg)

- sht30与bh1750共用I2C0(GPIO0_A1\GPIO0_A0)
- lcd屏幕使用SPI0
- K230D AI通信使用串口2(GPIO0_B2\GPIO0_B3)
- 升降电机使用PWM6(GPIO0_C6)
- rgb灯使用GPIO控制(GPIO0_PB5/GPIO0_PB4/GPIO1_PD0)

### 软件设计

#### 设备初始化

创建事件队列，用于处理按键、物联网和K230D AI指令。创建了四个线程：主逻辑处理、按键处理、IoT数据收发、K230D通信。

```c
void iot_smart_home_example()
{
    unsigned int thread_id_1;
    unsigned int thread_id_2;
    unsigned int thread_id_3;
    TSK_INIT_PARAM_S task_1 = {0};
    TSK_INIT_PARAM_S task_2 = {0};
    TSK_INIT_PARAM_S task_3 = {0};
    unsigned int ret = LOS_OK;

    smart_home_event_init();

    task_1.pfnTaskEntry = (TSK_ENTRY_FUNC)smart_desk_thread;
    task_1.uwStackSize = 2048;
    task_1.pcName = "smart desk thread";
    task_1.usTaskPrio = 24;
    ret = LOS_TaskCreate(&thread_id_1, &task_1);
    if (ret != LOS_OK)
    {
        printf("Falied to create task ret:0x%x\n", ret);
        return;
    }

    task_2.pfnTaskEntry = (TSK_ENTRY_FUNC)adc_key_thread;
    task_2.uwStackSize = 2048;
    task_2.pcName = "key thread";
    task_2.usTaskPrio = 24;
    ret = LOS_TaskCreate(&thread_id_2, &task_2);
    if (ret != LOS_OK)
    {
        printf("Falied to create task ret:0x%x\n", ret);
        return;
    }

    task_3.pfnTaskEntry = (TSK_ENTRY_FUNC)iot_thread;
    task_3.uwStackSize = 20480*5;
    task_3.pcName = "iot thread";
    task_3.usTaskPrio = 24;
    ret = LOS_TaskCreate(&thread_id_3, &task_3);
    if (ret != LOS_OK)
    {
        printf("Falied to create task ret:0x%x\n", ret);
        return;
    }
}
```

#### smart_desk_thread线程

在`smart_desk_thread`线程中初始化lcd、升降电机、led设备，并启动K230D通信。通过接收队列传输的数据进行判断显示。

```c
void smart_desk_thread(void *arg)
{
    double illumination_range = 50.0;
    double temperature_range = 35.0;
    double humidity_range = 80.0;

    e_iot_data iot_data = {0};

    i2c_dev_init();
    lcd_dev_init();
    lift_dev_init();
    light_dev_init();
    lcd_show_ui();

    while(1)
    {
        event_info_t event_info = {0};
        int ret = smart_home_event_wait(&event_info,3000);
        if(ret == LOS_OK){
            printf("event recv %d ,%d\n",event_info.event,event_info.data.iot_data);
            switch (event_info.event)
            {
                case event_key_press:
                    smart_home_key_process(event_info.data.key_no);
                    break;
                case event_iot_cmd:
                    smart_home_iot_cmd_process(event_info.data.iot_data);
                    break;
                case event_k230d_cmd:
                    smart_desk_k230d_cmd_process(event_info.data.k230d_data);
                    break;
               default:break;
            }
        }

        double temp,humi,lum;

        sht30_read_data(&temp,&humi);
        bh1750_read_data(&lum);

        lcd_set_illumination(lum);
        lcd_set_temperature(temp);
        lcd_set_humidity(humi);
        if (mqtt_is_connected())
        {
            iot_data.illumination = lum;
            iot_data.temperature = temp;
            iot_data.humidity = humi;
            iot_data.light_state = get_light_state();
            iot_data.motor_state = get_lift_state();
            send_msg_to_mqtt(&iot_data);
            lcd_set_network_state(true);
        }else{  
            lcd_set_network_state(false);
        }

        lcd_show_ui();
    }
}
```

在`k230d_comm_init()`中，创建`k230d comm`线程通过UART2接收K230D AI协处理器的指令并作出响应。

#### iot_thread线程

在`iot_thread`线程中连接WiFi、初始化mqtt协议。

```c
void iot_thread(void *args) {
  uint8_t mac_address[12] = {0x00, 0xdc, 0xb6, 0x90, 0x01, 0x00,0};

  char ssid[32]=ROUTE_SSID;
  char password[32]=ROUTE_PASSWORD;
  char mac_addr[32]={0};

  FlashDeinit();
  FlashInit();

  VendorSet(VENDOR_ID_WIFI_MODE, "STA", 3);
  VendorSet(VENDOR_ID_MAC, mac_address, 6);
  VendorSet(VENDOR_ID_WIFI_ROUTE_SSID, ssid, sizeof(ssid));
  VendorSet(VENDOR_ID_WIFI_ROUTE_PASSWD, password,sizeof(password));

reconnect:
  SetWifiModeOff();
  int ret = SetWifiModeOn();
  if(ret != 0){
    printf("wifi connect failed,please check wifi config and the AP!\n");
    return;
  }
  mqtt_init();

  while (1) {
    if (!wait_message()) {
      goto reconnect;
    }
    LOS_Msleep(1);
  }
}
```

#### K230D AI协处理器通信

RK2206通过UART2（GPIO0_B2 TX、GPIO0_B3 RX，115200 8N1）与K230D AI协处理器通信，使用行分隔JSON协议。

##### 硬件接线

| RK2206 (通晓开发板) | K230D | 说明 |
|---------------------|-------|------|
| UART2_TX (GPIO0_B2) | UART1_RX (GPIO40) | 交叉连接 |
| UART2_RX (GPIO0_B3) | UART1_TX (GPIO41) | 交叉连接 |
| GND | GND | 共地 |

##### JSON通信协议

RK2206每3秒向K230D发送传感器数据：

```json
{"type":"sensor","temp":25.5,"humi":60.2,"lum":1234.5,"light":0,"lift":0}
```

K230D可随时发送控制指令：

```json
{"type":"cmd","cmd":"light_on"}
{"type":"cmd","cmd":"light_off"}
{"type":"cmd","cmd":"lift_up"}
{"type":"cmd","cmd":"lift_down"}
{"type":"cmd","cmd":"lift_stop"}
```

RK2206执行后回复ACK：

```json
{"type":"ack","cmd":"light_on","result":"ok"}
```

##### K230D端程序

在K230D上运行`rk230d_test_phase1.py`，通过CanMV IDE或REPL执行。

#### 云平台

##### 创建云平台项目
登录华为云[IOTDA平台](https://console.huaweicloud.com/iotdm/)并开通*IoTDA实例*

点击`创建产品`。创建一个新产品。

添加`smartDesk`服务。

添加所需要的属性和命令。

在`我的设备`中，选择`注册设备`进行设备注册。

通晓开发板`iot.c`文件中修改MQTT密钥和ID。

```c
#define HOST_ADDR "YOUR_IOTDA_HOST"

#define CLIENT_ID "YOUR_IOTDA_CLIENT_ID"
#define DEVICE_ID  "YOUR_IOTDA_DEVICE_ID"
#define MQTT_DEVICES_PWD "YOUR_IOTDA_MQTT_PASSWORD"

```

## 编译调试

### 修改 BUILD.gn 文件

修改 `vendor/isoftstone/rk2206/sample` 路径下 BUILD.gn 文件，指定 `iot_smart_home_example` 参与编译。

```r
"./e1_iot_smart_home_hwiot:iot_smart_home_example",
```

修改 `device/rockchip/rk2206/sdk_liteos` 路径下 Makefile 文件，添加 `-liot_smart_home_example` 参与编译。

```r
hardware_LIBS = -lhal_iothardware -lhardware -liot_smart_home_example,
```

### 运行结果

示例代码编译烧录代码后，按下开发板的RESET按键，通过串口助手查看日志，显示如下：

```c
============= smart desk example ==============
======== data ========
illumination:396.67
temperature:31.48
humidity:52.59
======== state ========
light_state:0
lift_state:0
auto_state:1

============= smart desk example ==============
======== data ========
illumination:406.67
temperature:31.52
humidity:52.51
distance:1230mm
======== state ========
light_state:0
lift_state:0
auto_state:1
```

登录华为云IOTDA平台，显示智能书桌设备状态信息。
