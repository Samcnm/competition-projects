#include "bsp_vision_uart.h"

#define VISION_UART_RX_BUFFER_SIZE (256U)
#define VISION_UART_FRAME_DATA_SIZE (5U)

typedef struct
{
    volatile int16 x_mm;
    volatile uint8 valid;
    volatile uint8 confidence;
    volatile uint8 sequence;
    volatile uint32 age_ms;
    volatile uint32 received_bytes;
    volatile uint32 received_frames;
    volatile uint32 crc_errors;
    volatile uint32 rx_overflows;
} vision_latest_struct;

static volatile uint8 vision_rx_buffer[VISION_UART_RX_BUFFER_SIZE];
static volatile uint8 vision_rx_head = 0;
static volatile uint8 vision_rx_tail = 0;
static vision_latest_struct vision_latest = {0};

static uint8 vision_uart_crc8(const uint8 *data, uint8 length)
{
    uint8 crc = 0;
    uint8 i;
    uint8 bit;

    for (i = 0; i < length; i++)
    {
        crc ^= data[i];
        for (bit = 0; bit < 8; bit++)
        {
            if (crc & 0x80U)
            {
                crc = (uint8)((crc << 1) ^ 0x07U);
            }
            else
            {
                crc <<= 1;
            }
        }
    }
    return crc;
}

static void vision_uart_commit(uint8 sequence, uint8 valid, int16 x_mm,
                               uint8 confidence)
{
    vision_latest.sequence = sequence;
    vision_latest.valid = valid;
    vision_latest.x_mm = x_mm;
    vision_latest.confidence = confidence;
    vision_latest.age_ms = 0;
    vision_latest.received_frames++;
}

static void vision_uart_rx_callback(uint32 state, void *ptr)
{
    uint8 data;
    uint8 next_head;

    (void)state;
    (void)ptr;

    while (uart_query_byte(UART_0, &data))
    {
        vision_latest.received_bytes++;
        next_head = (uint8)(vision_rx_head + 1U);
        if (next_head == vision_rx_tail)
        {
            vision_latest.rx_overflows++;
        }
        else
        {
            vision_rx_buffer[vision_rx_head] = data;
            vision_rx_head = next_head;
        }
    }
}

static uint8 vision_uart_pop(uint8 *data)
{
    if (vision_rx_tail == vision_rx_head)
    {
        return 0;
    }

    *data = vision_rx_buffer[vision_rx_tail];
    vision_rx_tail = (uint8)(vision_rx_tail + 1U);
    return 1;
}

void vision_uart_init(void)
{
    vision_rx_head = 0;
    vision_rx_tail = 0;
    vision_latest.x_mm = 0;
    vision_latest.valid = 0;
    vision_latest.confidence = 0;
    vision_latest.sequence = 0;
    vision_latest.age_ms = 0xFFFFFFFFU;
    vision_latest.received_bytes = 0;
    vision_latest.received_frames = 0;
    vision_latest.crc_errors = 0;
    vision_latest.rx_overflows = 0;

    uart_init(UART_0, VISION_UART_BAUDRATE, UART0_TX_A28, UART0_RX_A31);
    uart_set_callback(UART_0, vision_uart_rx_callback, NULL);
    uart_set_interrupt_config(UART_0, UART_INTERRUPT_CONFIG_RX_ENABLE);
    interrupt_set_priority(UART0_INT_IRQn, 0);
}

void vision_uart_process(void)
{
    static uint8 parser_state = 0;
    static uint8 frame_data[VISION_UART_FRAME_DATA_SIZE];
    static uint8 frame_index = 0;
    static uint8 frame_crc = 0;
    uint8 data;

    while (vision_uart_pop(&data))
    {
        switch (parser_state)
        {
            case 0:
                if (data == VISION_UART_FRAME_HEAD_0)
                {
                    parser_state = 1;
                }
                break;

            case 1:
                if (data == VISION_UART_FRAME_HEAD_1)
                {
                    parser_state = 2;
                    frame_index = 0;
                }
                else if (data != VISION_UART_FRAME_HEAD_0)
                {
                    parser_state = 0;
                }
                break;

            case 2:
            case 3:
            case 4:
            case 5:
            case 6:
                frame_data[frame_index++] = data;
                if (frame_index >= VISION_UART_FRAME_DATA_SIZE)
                {
                    parser_state = 7;
                }
                else
                {
                    parser_state++;
                }
                break;

            case 7:
                frame_crc = vision_uart_crc8(frame_data, VISION_UART_FRAME_DATA_SIZE);
                if (data == frame_crc)
                {
                    int16 x_mm = (int16)((uint16)frame_data[2] |
                                         ((uint16)frame_data[3] << 8));
                    vision_uart_commit(frame_data[0], frame_data[1], x_mm,
                                       frame_data[4]);
                }
                else
                {
                    vision_latest.crc_errors++;
                }
                parser_state = 0;
                break;

            default:
                parser_state = 0;
                break;
        }
    }
}

void vision_uart_tick(uint32 elapsed_ms)
{
    if (vision_latest.age_ms < 0xFFFFFFFFU - elapsed_ms)
    {
        vision_latest.age_ms += elapsed_ms;
    }
    else
    {
        vision_latest.age_ms = 0xFFFFFFFFU;
    }
}

void vision_uart_get_latest(vision_uart_data_struct *data)
{
    if (data == NULL)
    {
        return;
    }

    data->x_mm = vision_latest.x_mm;
    data->valid = vision_latest.valid;
    data->confidence = vision_latest.confidence;
    data->sequence = vision_latest.sequence;
    data->age_ms = vision_latest.age_ms;
    data->received_bytes = vision_latest.received_bytes;
    data->received_frames = vision_latest.received_frames;
    data->crc_errors = vision_latest.crc_errors;
    data->rx_overflows = vision_latest.rx_overflows;
}

void vision_uart_set_internal_loopback(uint8 enable)
{
    if (enable)
    {
        DL_UART_enableLoopbackMode(UART0);
    }
    else
    {
        DL_UART_disableLoopbackMode(UART0);
    }
}

void vision_uart_mock_publish(uint8 sequence, uint8 valid, int16 x_mm, uint8 confidence)
{
    vision_uart_commit(sequence, valid, x_mm, confidence);
}

void vision_uart_send_test_frame(uint8 sequence, uint8 valid, int16 x_mm, uint8 confidence)
{
    uint8 frame[8];

    frame[0] = VISION_UART_FRAME_HEAD_0;
    frame[1] = VISION_UART_FRAME_HEAD_1;
    frame[2] = sequence;
    frame[3] = valid;
    frame[4] = (uint8)((uint16)x_mm & 0xFFU);
    frame[5] = (uint8)(((uint16)x_mm >> 8) & 0xFFU);
    frame[6] = confidence;
    frame[7] = vision_uart_crc8(&frame[2], VISION_UART_FRAME_DATA_SIZE);
    uart_write_buffer(UART_0, frame, sizeof(frame));
}
