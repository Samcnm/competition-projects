#include "bsp_gray.h"

#define GRAY_I2C_ADDRESS       (0x12)
#define GRAY_I2C_REGISTER      (0x30)
#define GRAY_I2C_CONTROL        (0x01)
#define GRAY_I2C_DELAY         (500)

volatile uint8 gray_raw[8] = {0};
volatile uint8 gray_i2c_status = 0;
volatile uint8 gray_i2c_online = 0;
volatile uint8 gray_i2c_ack_mask = 0;
volatile uint8 gray_i2c_detected_address = 0;
volatile uint8 gray_line_active_count = 0;
volatile int16 gray_line_error = 0;
static soft_iic_info_struct gray_iic;
static uint8 gray_ack_write_address;
static uint8 gray_ack_register;
static uint8 gray_ack_read_address;

static uint8 gray_scan_i2c_address(void)
{
    uint8 address;

    for (address = 0x08; address <= 0x77; address++)
    {
        soft_iic_start(&gray_iic);
        if (soft_iic_send_data(&gray_iic, address << 1))
        {
            soft_iic_stop(&gray_iic);
            return address;
        }
        soft_iic_stop(&gray_iic);
    }
    return 0;
}

static uint8 gray_read_status_register(uint8 register_name)
{
    uint8 data;

    /* Match the vendor example: write register, STOP, then read one byte. */
    soft_iic_start(&gray_iic);
    gray_ack_write_address = soft_iic_send_data(&gray_iic, GRAY_I2C_ADDRESS << 1);
    gray_ack_register = soft_iic_send_data(&gray_iic, register_name);
    soft_iic_stop(&gray_iic);

    soft_iic_start(&gray_iic);
    gray_ack_read_address = soft_iic_send_data(&gray_iic, (GRAY_I2C_ADDRESS << 1) | 0x01);
    data = soft_iic_read_data(&gray_iic, 1);
    soft_iic_stop(&gray_iic);

    return data;
}

void gray_init(void)
{
    /* Module documentation: SDA=PA16, SCL=PA15, 7-bit address=0x12. */
    soft_iic_init(&gray_iic, GRAY_I2C_ADDRESS, GRAY_I2C_DELAY, A15, A16);
    gray_i2c_detected_address = gray_scan_i2c_address();

    /* The supplier MSPM0 I2C example explicitly clears the calibration
       controller before reading the digital status register. This does not
       overwrite the saved black/white calibration values. */
    soft_iic_write_8bit_register(&gray_iic, GRAY_I2C_CONTROL, 1);
    system_delay_ms(200);
    soft_iic_write_8bit_register(&gray_iic, GRAY_I2C_CONTROL, 0);
    system_delay_ms(200);
}

void gray_read(void)
{
    uint8 i;

    gray_i2c_status = gray_read_status_register(GRAY_I2C_REGISTER);
    /* In the SeekFree software-I2C API, 1 means the slave pulled SDA low
       and acknowledged the byte; 0 means no ACK was received. */
    gray_i2c_ack_mask = (gray_ack_write_address ? 0x01 : 0x00) |
                        (gray_ack_register ? 0x02 : 0x00) |
                        (gray_ack_read_address ? 0x04 : 0x00);
    gray_i2c_online = (gray_i2c_ack_mask == 0x07);

    /* Physical channel verification:
       status bit7..bit0 maps directly to the module labels L1..L8.
       Keeping gray_raw[0] as L1 makes the error weights match the
       physical sensor positions. */
    static const uint8 gray_status_bit[GRAY_SENSOR_COUNT] =
        {7, 6, 5, 4, 3, 2, 1, 0};

    for (i = 0; i < GRAY_SENSOR_COUNT; i++)
    {
        gray_raw[i] = (gray_i2c_status >> gray_status_bit[i]) & 0x01;
    }
}

int16 gray_get_line_error(void)
{
    static const int8 gray_weight[GRAY_SENSOR_COUNT] =
        {-35, -25, -15, -5, 5, 15, 25, 35};
    int32 sum = 0;
    uint8 i;
    uint8 active_count = 0;

    /* The verified module polarity is black line = 0, white background = 1. */
    for (i = 0; i < GRAY_SENSOR_COUNT; i++)
    {
        if (gray_raw[i] == 0)
        {
            sum += gray_weight[i];
            active_count++;
        }
    }

    gray_line_active_count = active_count;
    if (active_count == 0)
    {
        gray_line_error = 0;
    }
    else
    {
        gray_line_error = (int16)(sum / active_count);
    }
    return gray_line_error;
}

void gray_sample_and_print(void)
{
    gray_read();

    printf("gray_i2c: status=0x%02X L1..L8=%d %d %d %d %d %d %d %d ack_ok=%d,%d,%d\r\n",
           gray_i2c_status,
           gray_raw[0], gray_raw[1], gray_raw[2], gray_raw[3],
           gray_raw[4], gray_raw[5], gray_raw[6], gray_raw[7],
           gray_ack_write_address, gray_ack_register, gray_ack_read_address);
}
