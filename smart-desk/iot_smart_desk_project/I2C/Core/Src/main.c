/*
 * STM32F103C8T6 I2C Slave + TB6612FNG Motor Driver — 完整最终版
 *
 * 硬件连线:
 *   PB6(SCL) → RK2206 GPIO0_A1
 *   PB7(SDA) → RK2206 GPIO0_A0
 *   GND      → GND
 *   PA9(TX)  → USB-TTL RX (串口调试)
 *
 * TB6612FNG 电机驱动:
 *   PA0(PWMA/TIM2_CH1) → TB6612 PWMA
 *   PA1                → TB6612 AIN1
 *   PA2                → TB6612 AIN2
 *   PA4                → TB6612 STBY
 *
 * 0.96 OLED (SSD1306 I2C):
 *   PB10(I2C2_SCL) → OLED SCL
 *   PB11(I2C2_SDA) → OLED SDA
 *   3.3V/GND       → OLED VCC/GND
 *
 * WS2812B 灯带 (SPI1+DMA):
 *   PA7(SPI1_MOSI) → WS2812B DIN
 *   5V/GND         → WS2812B VCC/GND
 *
 * 通信参数: I2C1 Slave addr=0x10, I2C2 Master addr=0x3C, USART 115200 8N1, HSI 8MHz
 *
 * I2C1 协议:
 *   传感器数据: "temp,humi,lum,light,lift,smoke,fan,height,seat\n"  (RK2206每3秒发)
 *   电机指令:   "MOTOR:0\n" / "MOTOR:1\n" / "MOTOR:2\n"
 *               0=停止, 1=正转(升), 2=反转(降)
 *   灯带指令:   "LED:R,G,B\n"  (R/G/B = 0-255 十进制)
 *   风扇指令:   "FAN:1\n" / "FAN:0\n"  (1=开 0=关)
 *
 * 已验证的事实:
 *   - HAL_Init() 在本板卡死，不能用
 *   - 裸寄存器操作完全正常（LED 闪烁测试通过）
 *   - SysTick 中断正常（Tick 计数器测试通过）
 *   - 总线在 HAL 版本中稳定（SHT30/BH1750 正常）
 *
 * 本方案: 完全裸寄存器，不依赖任何 HAL 函数
 */

#include "stm32f1xx.h"
#include <string.h>
#include <stdio.h>
#include <stdlib.h>

void Error_Handler(void) { while (1) {} }

/* ── 配置 ── */
#define I2C_ADDR   0x10
#define BUF_SIZE   64

/* ── TB6612FNG 电机引脚 ── */
#define MOTOR_PWMA_PIN  (1 << 0)   /* PA0 */
#define MOTOR_AIN1_PIN  (1 << 1)   /* PA1 */
#define MOTOR_AIN2_PIN  (1 << 2)   /* PA2 */
#define MOTOR_STBY_PIN  (1 << 4)   /* PA4 */

/* ── 全局变量 ── */
volatile uint8_t  rx_buf[BUF_SIZE];
volatile uint8_t  rx_len = 0;
volatile uint8_t  rx_rdy = 0;

/* ── 延时（约 1ms/循环 @ 8MHz）── */
static void delay(volatile unsigned int ms)
{
    while (ms--)
        for (volatile int i = 0; i < 8000; i++);
}

/* ── USART 单字符发送 ── */
static void uart_putc(char c)
{
    while (!(USART1->SR & (1 << 7)));  /* TXE */
    USART1->DR = c;
}

/* ── printf 重定向 ── */
int fputc(int ch, FILE *f)
{
    if (ch == '\n') uart_putc('\r');
    uart_putc(ch);
    return ch;
}

/* ── USART 发送字符串 ── */
static void uart_puts(const char *s)
{
    while (*s) uart_putc(*s++);
}

/* ── USART 发送十六进制 ── */
static void uart_puthex(uint32_t v)
{
    for (int i = 28; i >= 0; i -= 4) {
        uint8_t d = (v >> i) & 0xF;
        uart_putc(d < 10 ? '0' + d : 'A' + d - 10);
    }
}

/* ═══════════════════════════════════════════════════════════════
   TB6612FNG 电机驱动
   ═══════════════════════════════════════════════════════════════ */

/* 电机方向: 0=停, 1=正转, 2=反转 */
static int motor_current_dir = 0;

/* ── TB6612 B通道 风扇: PA3=BIN1, PB1=BIN2, PA6=PWMB(TIM3_CH1) ── */
static void fan_init(void) {
    RCC->APB2ENR |= (1<<2)|(1<<3);          /* IOPA + IOPB */

    /* PA3, PB1, PA6: 全部推挽输出 */
    GPIOA->CRL &= ~((0xF<<12)|(0xF<<24));
    GPIOA->CRL |=  (0x3<<12)|(0x3<<24);     /* PA3+PA6=推挽50MHz */
    GPIOB->CRL &= ~(0xF<<4);
    GPIOB->CRL |=  (0x3<<4);                /* PB1=推挽50MHz */

    GPIOA->ODR &= ~((1<<3)|(1<<6));          /* BIN1=PWMB=L */
    GPIOB->ODR &= ~(1<<1);                   /* BIN2=L */
    printf("[FAN] TB6612 B-ch init OK (PA6+PA3+PB1 GPIO mode)\r\n");
}

static void fan_set(int on) {
    if (on) {
        GPIOA->ODR |=  ((1<<3)|(1<<6));      /* BIN1=H PWMB=H */
        GPIOB->ODR &= ~(1<<1);               /* BIN2=L */
    } else {
        GPIOA->ODR &= ~((1<<3)|(1<<6));      /* BIN1=L PWMB=L */
        GPIOB->ODR &= ~(1<<1);               /* BIN2=L */
    }
    printf("[FAN] %s (PA3=%d PA6=%d PB1=%d)\r\n",
           on ? "ON" : "OFF",
           (GPIOA->ODR>>3)&1, (GPIOA->ODR>>6)&1, (GPIOB->ODR>>1)&1);
}

/***************************************************************
* 函数名称: motor_init
* 说    明: 初始化 TB6612FNG 控制引脚和 TIM2 PWM
*            PA0=PWMA(TIM2_CH1), PA1=AIN1, PA2=AIN2, PA4=STBY
* 参    数: 无
* 返 回 值: 无
***************************************************************/
static void motor_init(void)
{
    /* ── 1. 开启 GPIOA 和 TIM2 时钟 ── */
    RCC->APB2ENR |= (1 << 2)     /* IOPA */
                 |  (1 << 0);    /* AFIO（TIM2 重映射可能需要） */

    RCC->APB1ENR |= (1 << 0);    /* TIM2EN */

    /* ── 2. GPIO 配置 ── */
    /* PA0: 复用推挽输出 50MHz (TIM2_CH1 PWM) */
    GPIOA->CRL &= ~((0xF << 0) | (0xF << 4) | (0xF << 8) | (0xF << 16));
    GPIOA->CRL |=  (0xB << 0)    /* PA0 = AF 推挽 50MHz */
                |  (0x3 << 4)    /* PA1 = 通用推挽 50MHz */
                |  (0x3 << 8)    /* PA2 = 通用推挽 50MHz */
                |  (0x3 << 16);  /* PA4 = 通用推挽 50MHz */

    /* 初始状态: 全部低电平 */
    GPIOA->ODR &= ~(MOTOR_PWMA_PIN | MOTOR_AIN1_PIN | MOTOR_AIN2_PIN | MOTOR_STBY_PIN);

    /* ── 3. TIM2 配置（PWM 输出，CH1 = PA0）── */
    /* 预分频: 8MHz / 8 = 1MHz */
    TIM2->PSC = 7;
    /* 自动重载: 1MHz / 1000 = 1KHz PWM 频率 */
    TIM2->ARR = 999;

    /* CH1: PWM模式1, 输出极性高 */
    TIM2->CCMR1 &= ~(0x7 << 4);
    TIM2->CCMR1 |=  (0x6 << 4);   /* OC1M = 110 (PWM mode 1) */
    TIM2->CCMR1 |=  (1 << 3);     /* OC1PE: 预装载使能 */
    TIM2->CCER  |=  (1 << 0);     /* CC1E: 输出使能, 高有效 */

    /* 初始占空比 0% */
    TIM2->CCR1 = 0;

    /* 启动 TIM2 */
    TIM2->CR1 |= (1 << 7);        /* ARPE: 自动重载预装载 */
    TIM2->EGR  |= (1 << 0);       /* UG: 更新生成 */
    TIM2->CR1  |= (1 << 0);       /* CEN: 使能计数器 */

    /* ── 4. STBY 拉高使能驱动芯片 ── */
    GPIOA->ODR |= MOTOR_STBY_PIN;

    printf("[MOTOR] TB6612FNG init OK (PA0=PWM, PA1=AIN1, PA2=AIN2, PA4=STBY)\r\n");
}

/***************************************************************
* 函数名称: motor_set
* 说    明: 设置电机方向和速度
*           dir: 0=停止, 1=正转(CW), 2=反转(CCW)
* 参    数: int dir 方向
* 返 回 值: 无
***************************************************************/
static void motor_set(int dir)
{
    if (dir == motor_current_dir)
        return;

    switch (dir) {
    case 0:  /* 停止: AIN1=L, AIN2=L, PWM=0 */
        GPIOA->ODR &= ~(MOTOR_AIN1_PIN | MOTOR_AIN2_PIN);
        TIM2->CCR1 = 0;
        printf("[MOTOR] Stop\r\n");
        break;

    case 1:  /* 正转(CW): AIN1=H, AIN2=L, PWM=70% */
        GPIOA->ODR &= ~MOTOR_AIN2_PIN;
        GPIOA->ODR |=  MOTOR_AIN1_PIN;
        TIM2->CCR1 = 700;   /* 70% 占空比 */
        printf("[MOTOR] Forward (CW) PWM=70%%\r\n");
        break;

    case 2:  /* 反转(CCW): AIN1=L, AIN2=H, PWM=70% */
        GPIOA->ODR &= ~MOTOR_AIN1_PIN;
        GPIOA->ODR |=  MOTOR_AIN2_PIN;
        TIM2->CCR1 = 700;   /* 70% 占空比 */
        printf("[MOTOR] Reverse (CCW) PWM=70%%\r\n");
        break;

    default:
        return;
    }

    motor_current_dir = dir;
}

/* ═══════════════════════════════════════════════════════════════
   SSD1306 OLED 驱动 (I2C2: PB10=SCL, PB11=SDA)
   ═══════════════════════════════════════════════════════════════ */

#define OLED_ADDR  0x3C

/* ── I2C2 初始化（主模式 400KHz）── */
static void oled_i2c_init(void)
{
    RCC->APB1ENR |= (1 << 22);          /* I2C2EN */
    RCC->APB2ENR |= (1 << 3);           /* IOPB */

    /* PB10(SCL), PB11(SDA): AF 开漏 50MHz */
    GPIOB->CRH &= ~(0xFF << 8);
    GPIOB->CRH |=  (0xFF << 8);

    I2C2->CR1 = (1 << 15);              /* SWRST */
    I2C2->CR1 = 0;

    I2C2->CR2  = 8;                     /* FREQ = 8MHz */
    I2C2->CCR  = 10;                    /* 400KHz: 8M/(2*10)=400K */
    I2C2->TRISE = 3;                    /* 400KHz 模式上升时间 */
    I2C2->CR1  = (1 << 0);              /* PE */
}

/* ── I2C2 起始 + 发送地址 ── */
static int oled_i2c_start(void)
{
    volatile int timeout = 10000;
    I2C2->CR1 |= (1 << 8);              /* START */
    while (!(I2C2->SR1 & (1 << 0)) && --timeout); /* 等 SB */
    if (timeout <= 0) return -1;
    I2C2->DR = (OLED_ADDR << 1);        /* 地址 + Write */
    timeout = 10000;
    while (!(I2C2->SR1 & (1 << 1)) && --timeout); /* 等 ADDR */
    if (timeout <= 0) return -1;
    (void)I2C2->SR2;                    /* 清 ADDR */
    return 0;
}

/* ── I2C2 停止 ── */
static void oled_i2c_stop(void)
{
    I2C2->CR1 |= (1 << 9);              /* STOP */
    for (volatile int i = 0; i < 1000; i++);
}

/* ── I2C2 发送一个字节 ── */
static void oled_i2c_write(uint8_t dat)
{
    volatile int timeout = 10000;
    while (!(I2C2->SR1 & (1 << 7)) && --timeout); /* 等 TXE */
    I2C2->DR = dat;
    while (!(I2C2->SR1 & (1 << 2)) && --timeout); /* 等 BTF */
}

/* ── 写命令 ── */
static void oled_write_cmd(uint8_t cmd)
{
    oled_i2c_start();
    oled_i2c_write(0x00);               /* 命令模式 */
    oled_i2c_write(cmd);
    oled_i2c_stop();
}

/* ── 写数据 ── */
static void oled_write_data(uint8_t dat)
{
    oled_i2c_start();
    oled_i2c_write(0x40);               /* 数据模式 */
    oled_i2c_write(dat);
    oled_i2c_stop();
}

/* ── 6x8 字体（ASCII 0x20-0x7E，共95字符）── */
static const uint8_t font6x8[][6] = {
    {0x00,0x00,0x00,0x00,0x00,0x00}, /*   */
    {0x00,0x00,0x5F,0x00,0x00,0x00}, /* ! */
    {0x00,0x07,0x00,0x07,0x00,0x00}, /* " */
    {0x14,0x7F,0x14,0x7F,0x14,0x00}, /* # */
    {0x24,0x2A,0x7F,0x2A,0x12,0x00}, /* $ */
    {0x23,0x13,0x08,0x64,0x62,0x00}, /* % */
    {0x36,0x49,0x55,0x22,0x50,0x00}, /* & */
    {0x00,0x05,0x03,0x00,0x00,0x00}, /* ' */
    {0x00,0x1C,0x22,0x41,0x00,0x00}, /* ( */
    {0x00,0x41,0x22,0x1C,0x00,0x00}, /* ) */
    {0x08,0x2A,0x1C,0x2A,0x08,0x00}, /* * */
    {0x08,0x08,0x3E,0x08,0x08,0x00}, /* + */
    {0x00,0x50,0x30,0x00,0x00,0x00}, /* , */
    {0x08,0x08,0x08,0x08,0x08,0x00}, /* - */
    {0x00,0x60,0x60,0x00,0x00,0x00}, /* . */
    {0x20,0x10,0x08,0x04,0x02,0x00}, /* / */
    {0x3E,0x51,0x49,0x45,0x3E,0x00}, /* 0 */
    {0x00,0x42,0x7F,0x40,0x00,0x00}, /* 1 */
    {0x42,0x61,0x51,0x49,0x46,0x00}, /* 2 */
    {0x21,0x41,0x45,0x4B,0x31,0x00}, /* 3 */
    {0x18,0x14,0x12,0x7F,0x10,0x00}, /* 4 */
    {0x27,0x45,0x45,0x45,0x39,0x00}, /* 5 */
    {0x3C,0x4A,0x49,0x49,0x30,0x00}, /* 6 */
    {0x01,0x71,0x09,0x05,0x03,0x00}, /* 7 */
    {0x36,0x49,0x49,0x49,0x36,0x00}, /* 8 */
    {0x06,0x49,0x49,0x29,0x1E,0x00}, /* 9 */
    {0x00,0x36,0x36,0x00,0x00,0x00}, /* : */
    {0x00,0x56,0x36,0x00,0x00,0x00}, /* ; */
    {0x00,0x08,0x14,0x22,0x41,0x00}, /* < */
    {0x14,0x14,0x14,0x14,0x14,0x00}, /* = */
    {0x41,0x22,0x14,0x08,0x00,0x00}, /* > */
    {0x02,0x01,0x51,0x09,0x06,0x00}, /* ? */
    {0x32,0x49,0x79,0x41,0x3E,0x00}, /* @ */
    {0x7E,0x11,0x11,0x11,0x7E,0x00}, /* A */
    {0x7F,0x49,0x49,0x49,0x36,0x00}, /* B */
    {0x3E,0x41,0x41,0x41,0x22,0x00}, /* C */
    {0x7F,0x41,0x41,0x22,0x1C,0x00}, /* D */
    {0x7F,0x49,0x49,0x49,0x41,0x00}, /* E */
    {0x7F,0x09,0x09,0x01,0x01,0x00}, /* F */
    {0x3E,0x41,0x41,0x51,0x32,0x00}, /* G */
    {0x7F,0x08,0x08,0x08,0x7F,0x00}, /* H */
    {0x00,0x41,0x7F,0x41,0x00,0x00}, /* I */
    {0x20,0x40,0x41,0x3F,0x01,0x00}, /* J */
    {0x7F,0x08,0x14,0x22,0x41,0x00}, /* K */
    {0x7F,0x40,0x40,0x40,0x40,0x00}, /* L */
    {0x7F,0x02,0x04,0x02,0x7F,0x00}, /* M */
    {0x7F,0x04,0x08,0x10,0x7F,0x00}, /* N */
    {0x3E,0x41,0x41,0x41,0x3E,0x00}, /* O */
    {0x7F,0x09,0x09,0x09,0x06,0x00}, /* P */
    {0x3E,0x41,0x51,0x21,0x5E,0x00}, /* Q */
    {0x7F,0x09,0x19,0x29,0x46,0x00}, /* R */
    {0x46,0x49,0x49,0x49,0x31,0x00}, /* S */
    {0x01,0x01,0x7F,0x01,0x01,0x00}, /* T */
    {0x3F,0x40,0x40,0x40,0x3F,0x00}, /* U */
    {0x1F,0x20,0x40,0x20,0x1F,0x00}, /* V */
    {0x7F,0x20,0x18,0x20,0x7F,0x00}, /* W */
    {0x63,0x14,0x08,0x14,0x63,0x00}, /* X */
    {0x03,0x04,0x78,0x04,0x03,0x00}, /* Y */
    {0x61,0x51,0x49,0x45,0x43,0x00}, /* Z */
    {0x00,0x00,0x7F,0x41,0x41,0x00}, /* [ */
    {0x02,0x04,0x08,0x10,0x20,0x00}, /* \ */
    {0x41,0x41,0x7F,0x00,0x00,0x00}, /* ] */
    {0x04,0x02,0x01,0x02,0x04,0x00}, /* ^ */
    {0x40,0x40,0x40,0x40,0x40,0x00}, /* _ */
    {0x00,0x01,0x02,0x04,0x00,0x00}, /* ` */
    {0x20,0x54,0x54,0x54,0x78,0x00}, /* a */
    {0x7F,0x48,0x44,0x44,0x38,0x00}, /* b */
    {0x38,0x44,0x44,0x44,0x20,0x00}, /* c */
    {0x38,0x44,0x44,0x48,0x7F,0x00}, /* d */
    {0x38,0x54,0x54,0x54,0x18,0x00}, /* e */
    {0x08,0x7E,0x09,0x01,0x02,0x00}, /* f */
    {0x08,0x14,0x54,0x54,0x3C,0x00}, /* g */
    {0x7F,0x08,0x04,0x04,0x78,0x00}, /* h */
    {0x00,0x44,0x7D,0x40,0x00,0x00}, /* i */
    {0x20,0x40,0x44,0x3D,0x00,0x00}, /* j */
    {0x00,0x7F,0x10,0x28,0x44,0x00}, /* k */
    {0x00,0x41,0x7F,0x40,0x00,0x00}, /* l */
    {0x7C,0x04,0x18,0x04,0x78,0x00}, /* m */
    {0x7C,0x08,0x04,0x04,0x78,0x00}, /* n */
    {0x38,0x44,0x44,0x44,0x38,0x00}, /* o */
    {0x7C,0x14,0x14,0x14,0x08,0x00}, /* p */
    {0x08,0x14,0x14,0x18,0x7C,0x00}, /* q */
    {0x7C,0x08,0x04,0x04,0x08,0x00}, /* r */
    {0x48,0x54,0x54,0x54,0x20,0x00}, /* s */
    {0x04,0x3F,0x44,0x40,0x20,0x00}, /* t */
    {0x3C,0x40,0x40,0x20,0x7C,0x00}, /* u */
    {0x1C,0x20,0x40,0x20,0x1C,0x00}, /* v */
    {0x3C,0x40,0x30,0x40,0x3C,0x00}, /* w */
    {0x44,0x28,0x10,0x28,0x44,0x00}, /* x */
    {0x0C,0x50,0x50,0x50,0x3C,0x00}, /* y */
    {0x44,0x64,0x54,0x4C,0x44,0x00}, /* z */
    {0x00,0x08,0x36,0x41,0x00,0x00}, /* { */
    {0x00,0x00,0x7F,0x00,0x00,0x00}, /* | */
    {0x00,0x41,0x36,0x08,0x00,0x00}, /* } */
    {0x08,0x08,0x2A,0x1C,0x08,0x00}, /* ~ */
};

/* ── 设置光标 ── */
static void oled_set_cursor(uint8_t x, uint8_t page)
{
    oled_write_cmd(0xB0 + page);        /* 页地址 */
    oled_write_cmd(0x00 + (x & 0x0F));  /* 列低 */
    oled_write_cmd(0x10 + (x >> 4));    /* 列高 */
}

/* ── 清屏 ── */
static void oled_clear(void)
{
    for (uint8_t p = 0; p < 8; p++) {
        oled_set_cursor(0, p);
        for (uint8_t c = 0; c < 128; c++)
            oled_write_data(0x00);
    }
}

/* ── 显示字符串（6x8字体）── */
static void oled_show_string(uint8_t x, uint8_t page, const char *s)
{
    while (*s) {
        if (x > 122) { x = 0; page++; }
        oled_set_cursor(x, page);
        uint8_t idx = (*s >= ' ' && *s <= '~') ? (*s - ' ') : 0;
        for (int i = 0; i < 6; i++) {
            oled_write_data(font6x8[idx][i]);
        }
        x += 6;
        s++;
    }
}

/* ── 显示整数 ── */
static void oled_show_int(uint8_t x, uint8_t page, int num)
{
    char buf[16];
    int len = 0, n = num;
    if (n < 0) n = -n;
    do { buf[len++] = '0' + (n % 10); n /= 10; } while (n);
    if (num < 0) buf[len++] = '-';
    for (int i = len - 1; i >= 0; i--) {
        if (x > 122) { x = 0; page++; }
        oled_set_cursor(x, page);
        uint8_t idx = buf[i] - ' ';
        for (int j = 0; j < 6; j++) oled_write_data(font6x8[idx][j]);
        x += 6;
    }
}

/* ── 显示一位小数 ── */
static void oled_show_float1(uint8_t x, uint8_t page, float v)
{
    int whole = (int)v;
    int frac  = (int)((v - whole) * 10);
    if (frac < 0) frac = -frac;
    oled_show_int(x, page, whole);
    oled_set_cursor(x + 18, page);
    uint8_t dot = '.' - ' ';
    for (int i = 0; i < 6; i++) oled_write_data(font6x8[dot][i]);
    oled_show_int(x + 24, page, frac);
}

/* ── OLED 初始化 ── */
static void oled_init(void)
{
    oled_i2c_init();
    for (volatile int i = 0; i < 100000; i++); /* 等 OLED 上电 */

    uint8_t cmds[] = {
        0xAE, 0xD5, 0x80, 0xA8, 0x3F, 0xD3, 0x00, 0x40,
        0x8D, 0x14, 0x20, 0x00, 0xA1, 0xC8, 0xDA, 0x12,
        0x81, 0xCF, 0xD9, 0xF1, 0xDB, 0x40, 0xA4, 0xA6,
        0xAF
    };
    for (int i = 0; i < sizeof(cmds); i++)
        oled_write_cmd(cmds[i]);
    oled_clear();
}

/* ═══════════════════════════════════════════════════════════════
   WS2812B SPI 驱动 (SPI1 MOSI=PA7)
   ═══════════════════════════════════════════════════════════════ */

#define WS_LEDS   120
#define WS_BYTES   (WS_LEDS * 12)
static uint8_t ws_buf[WS_BYTES + 60];

static void ws_encode(uint8_t *o, uint8_t c) {
    static const uint8_t t[4] = {0x88,0x8E,0xE8,0xEE};
    o[0]=t[c>>6]; o[1]=t[(c>>4)&3]; o[2]=t[(c>>2)&3]; o[3]=t[c&3];
}

static void ws2812_init(void) {
    RCC->APB2ENR |= (1<<2)|(1<<12);
    GPIOA->CRL &= ~((0xF<<20)|(0xF<<28));
    GPIOA->CRL |= (0xB<<20)|(0xB<<28);  /* PA5=SCK, PA7=MOSI */
    SPI1->CR1 = (1<<2)|(1<<9)|(1<<8)|(1<<6);  /* MSTR+SSM+SSI+SPE, 4MHz */
    for(int i=0;i<WS_BYTES+60;i++) ws_buf[i]=0x88;
    printf("[WS2812] SPI init OK (PA7, %d LEDs)\r\n", WS_LEDS);
}

static void ws2812_set(uint8_t r, uint8_t g, uint8_t b) {
    for(int i=0;i<WS_LEDS;i++) {
        ws_encode(&ws_buf[i*12+0],g);
        ws_encode(&ws_buf[i*12+4],r);
        ws_encode(&ws_buf[i*12+8],b);
    }
    for(int i=0;i<WS_BYTES+60;i++) { while(!(SPI1->SR&(1<<1))); SPI1->DR=ws_buf[i]; }
    while(SPI1->SR&(1<<7));
}
/* ═══════════════════════════════════════════════════════════════
   I2C1 中断服务程序
   ═══════════════════════════════════════════════════════════════ */
void I2C1_EV_IRQHandler(void)
{
    uint16_t sr1 = I2C1->SR1;

    /* ADDR: 本机地址被匹配 */
    if (sr1 & (1 << 1)) {
        (void)I2C1->SR2;         /* 读 SR2 清 ADDR */
        rx_len = 0;
        return;                   /* 下次中断处理数据 */
    }

    /* RXNE: 收到一个字节 */
    if (sr1 & (1 << 6)) {
        if (rx_len < BUF_SIZE)
            rx_buf[rx_len++] = I2C1->DR;
        return;
    }

    /* STOPF: 主机发了 STOP */
    if (sr1 & (1 << 4)) {
        (void)I2C1->SR1;         /* 读 SR1 */
        I2C1->CR1 |= (1 << 0);   /* 写 CR1.PE 清 STOPF */
        rx_rdy = 1;
        return;
    }
}

void I2C1_ER_IRQHandler(void)
{
    /* 读 SR1 清错误标志，写 CR1 恢复 */
    (void)I2C1->SR1;
    I2C1->CR1 |= (1 << 0);
}

/* ═══════════════════════════════════════════════════════════════
   主程序
   ═══════════════════════════════════════════════════════════════ */
int main(void)
{
    /* ── 1. 时钟：HSI 8MHz（默认就是，但显式确保）── */
    RCC->CR |= (1 << 0);                /* HSION */
    while (!(RCC->CR & (1 << 1)));      /* 等 HSI 稳定 */
    RCC->CFGR = 0;                       /* HSI = SYSCLK, 无分频 */

    /* ── 2. 启动 GPIO 时钟 ── */
    RCC->APB2ENR |= (1 << 2)     /* IOPA */
                 |  (1 << 3)     /* IOPB */
                 |  (1 << 4)     /* IOPC */
                 |  (1 << 14);   /* USART1 */

    /* ── 3. LED (PC13)：推挽输出 2MHz ── */
    GPIOC->CRH &= ~(0xF << 20);
    GPIOC->CRH |= (0x2 << 20);
    GPIOC->ODR |= (1 << 13);      /* 初始灭 */

    /* ── 4. USART1 (PA9=TX, PA10=RX) ── */
    GPIOA->CRH &= ~((0xF << 4) | (0xF << 8));
    GPIOA->CRH |= (0xB << 4)      /* PA9 = AF 推挽 50MHz */
               |  (0x4 << 8);     /* PA10 = 浮空输入 */

    USART1->BRR = 8000000 / 115200;      /* 69 → 115200 */
    USART1->CR1 = (1 << 3)        /* TE */
                | (1 << 2)        /* RE */
                | (1 << 13);      /* UE */

    /* ── 5. 启动 I2C1 时钟 ── */
    RCC->APB1ENR |= (1 << 21);    /* I2C1EN */

    /* ── 6. GPIO: PB6(SCL), PB7(SDA) AF 开漏 50MHz ── */
    GPIOB->CRL &= ~(0xFF << 24);
    GPIOB->CRL |= (0xFF << 24);

    /* ── 7. I2C1 初始化（全部寄存器手动配）── */
    I2C1->CR1 = (1 << 15);        /* SWRST */
    I2C1->CR1 = 0;                /* 清 SWRST */

    I2C1->CR2  = 8;               /* FREQ = APB1 = 8MHz */
    I2C1->CCR  = 40;              /* Standard 100KHz（Slave 模式其实不用） */
    I2C1->TRISE = 9;              /* 100KHz 模式上升时间 */
    I2C1->OAR1 = (I2C_ADDR << 1); /* 7-bit 地址 0x10 */

    /* CR2: FREQ=8 + ITBUFEN + ITEVTEN + ITERREN */
    I2C1->CR2  = 8 | (1 << 10) | (1 << 9) | (1 << 8);

    /* CR1: PE + ACK */
    I2C1->CR1  = (1 << 0) | (1 << 10);

    /* ── 8. NVIC 使能 I2C1 中断 ── */
    NVIC_EnableIRQ(I2C1_EV_IRQn);   /* IRQ 31 */
    NVIC_EnableIRQ(I2C1_ER_IRQn);   /* IRQ 32 */

    /* ── 9. 初始化 TB6612FNG 电机驱动 ── */
    motor_init();

    /* ── 10. 初始化 OLED ── */
    oled_init();
    oled_show_string(0, 0, "Smoke:-- ppm");
    oled_show_string(0, 2, "H:-- mm ---");
    oled_show_string(0, 4, "Fan:-- Lgt:--");

    /* ── 11. 初始化 WS2812B ── */
    ws2812_init();
    ws2812_set(0, 0, 0);

    fan_init();
    fan_set(0);

    /* ── 12. 启动信息 ── */
    uart_puts("\r\n=================================\r\n");
    uart_puts("STM32 I2C Slave + TB6612FNG + OLED Ready\r\n");
    uart_puts("Addr: 0x10  Bus: I2C1(PB6/7)  Baud: 115200\r\n");
    uart_puts("Motor: PA0=PWMA PA1=AIN1 PA2=AIN2 PA4=STBY\r\n");
    uart_puts("OLED: I2C2(PB10/11) 0.96 SSD1306\r\n");
    uart_puts("CR1="); uart_puthex(I2C1->CR1);
    uart_puts(" CR2="); uart_puthex(I2C1->CR2);
    uart_puts(" OAR1="); uart_puthex(I2C1->OAR1);
    uart_puts("\r\n=================================\r\n\r\n");

    /* ── 12. 主循环 ── */
    char   line[BUF_SIZE + 32];
    double temp, humi, lum;
    int    light, lift;
    float  smoke;
    int    fan, height, seat;

    for (;;) {
        if (rx_rdy) {
            rx_rdy = 0;

            /* 拷贝数据 */
            memcpy(line, (const void *)rx_buf, rx_len);
            line[rx_len] = '\0';

            /* ── 判断协议类型 ── */
            if (strncmp(line, "MOTOR:", 6) == 0) {
                int cmd = atoi(line + 6);
                motor_set(cmd);
            } else if (strncmp(line, "LED:", 4) == 0) {
                int r = 0, g = 0, b = 0;
                sscanf(line, "LED:%d,%d,%d", &r, &g, &b);
                ws2812_set((uint8_t)r, (uint8_t)g, (uint8_t)b);
                printf("[LED] R=%d G=%d B=%d\r\n", r, g, b);
            } else if (strncmp(line, "FAN:", 4) == 0) {
                int on = atoi(line + 4);
                fan_set(on);
                printf("[FAN] CMD: %s\r\n", on ? "ON" : "OFF");
            } else {
                /* 传感器数据: "temp,humi,lum,light,lift,smoke,fan,height,seat" */
                int n = sscanf(line, "%lf,%lf,%lf,%d,%d,%f,%d,%d,%d",
                               &temp, &humi, &lum, &light, &lift,
                               &smoke, &fan, &height, &seat);
                if (n >= 5) {
                    if (n < 9) { height = 0; seat = 0; }
                    printf("[RK2206] T=%.1fC H=%.1f%% L=%.1flx Smoke=%.0fppm "
                           "Fan=%s H=%dmm Seat=%s\r\n",
                           temp, humi, lum, (double)smoke,
                           fan ? "ON" : "OFF", height, seat ? "YES" : "NO");

                    /* ── OLED 显示（三行）── */
                    char oled_line[22];
                    snprintf(oled_line, sizeof(oled_line), "Smoke:%-4dppm", (int)smoke);
                    oled_show_string(0, 0, oled_line);
                    snprintf(oled_line, sizeof(oled_line), "H:%-4dmm %-4s",
                             height, seat ? "Seat" : "Away");
                    oled_show_string(0, 2, oled_line);
                    snprintf(oled_line, sizeof(oled_line), "Fan:%-3s Lgt:%-3s",
                             fan ? "ON" : "OFF", light ? "ON" : "OFF");
                    oled_show_string(0, 4, oled_line);
                } else {
                    printf("[RAW] %s\r\n", line);
                }
            }
        }
    }
}
