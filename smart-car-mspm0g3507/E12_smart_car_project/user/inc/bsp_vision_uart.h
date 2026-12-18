#ifndef BSP_VISION_UART_H
#define BSP_VISION_UART_H

#include "zf_common_headfile.h"

#define VISION_UART_BAUDRATE       (115200U)
#define VISION_UART_FRAME_HEAD_0   (0xAAU)
#define VISION_UART_FRAME_HEAD_1   (0x55U)

typedef struct
{
    int16 x_mm;
    uint8 valid;
    uint8 confidence;
    uint8 sequence;
    uint32 age_ms;
    uint32 received_bytes;
    uint32 received_frames;
    uint32 crc_errors;
    uint32 rx_overflows;
} vision_uart_data_struct;

void vision_uart_init(void);
void vision_uart_process(void);
void vision_uart_tick(uint32 elapsed_ms);
void vision_uart_get_latest(vision_uart_data_struct *data);
void vision_uart_set_internal_loopback(uint8 enable);
void vision_uart_mock_publish(uint8 sequence, uint8 valid, int16 x_mm, uint8 confidence);
void vision_uart_send_test_frame(uint8 sequence, uint8 valid, int16 x_mm, uint8 confidence);

#endif
