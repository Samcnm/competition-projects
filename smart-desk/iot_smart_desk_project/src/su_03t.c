/**
 * SU-03T 语音模块 — 与 K230D 共用 UART2 (EUART2_M1)
 *
 * K230D 和 SU-03T 在 PCB 上已桥接到同一对 TX/RX 线(E53排针 J1-9/10)。
 * k230d_comm.c 统一接收 UART2 数据，按首字节分发：
 *   首字节 '{' → K230D JSON
 *   首字节 0x01-0x03 → SU-03T 二进制命令
 *
 * 本文件仅提供 su03t_send_double_msg() 发送回复给语音模块。
 */
#include "su_03t.h"
#include "iot_uart.h"

#define UART2_HANDLE  EUART2_M1

void su03t_send_double_msg(uint8_t index, double dat)
{
    uint8_t buf[50] = {0};
    uint8_t *p = buf;
    uint8_t *d = (uint8_t *)&dat;

    *p++ = 0xAA;
    *p++ = 0x55;
    *p++ = index;
    for (int i = 0; i < 8; i++)
        *p++ = d[i];
    *p++ = 0x55;
    *p++ = 0xAA;

    IoTUartWrite(UART2_HANDLE, buf, sizeof(buf));
}
