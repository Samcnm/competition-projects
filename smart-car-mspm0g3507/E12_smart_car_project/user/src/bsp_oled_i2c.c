#include "bsp_oled_i2c.h"

#define OLED_I2C_ADDRESS_DEFAULT (0x3C)
#define OLED_I2C_ADDRESS_ALT     (0x3D)
#define OLED_I2C_DELAY         (500)
#define OLED_I2C_SCL           (B2)
#define OLED_I2C_SDA           (B3)
#define OLED_I2C_WIDTH         (128)
#define OLED_LINE_SENSOR_COUNT (8)

static soft_iic_info_struct oled_iic;
static uint8 oled_address = OLED_I2C_ADDRESS_DEFAULT;

uint8 oled_i2c_address(void)
{
    return oled_address;
}

uint8 oled_i2c_bus_state(void)
{
    return (uint8)((gpio_get_level(OLED_I2C_SCL) << 1) |
                   gpio_get_level(OLED_I2C_SDA));
}

static void oled_i2c_recover_bus(void)
{
    uint8 pulse;

    gpio_high(OLED_I2C_SDA);
    for (pulse = 0; pulse < 9; pulse++)
    {
        gpio_low(OLED_I2C_SCL);
        system_delay_us(5);
        gpio_high(OLED_I2C_SCL);
        system_delay_us(5);
    }
    soft_iic_stop(&oled_iic);
}

static void oled_i2c_write_command(uint8 command)
{
    soft_iic_start(&oled_iic);
    soft_iic_send_data(&oled_iic, oled_address << 1);
    soft_iic_send_data(&oled_iic, 0x00);
    soft_iic_send_data(&oled_iic, command);
    soft_iic_stop(&oled_iic);
}

static uint8 oled_i2c_probe(void)
{
    uint8 acknowledged;

    soft_iic_start(&oled_iic);
    acknowledged = soft_iic_send_data(&oled_iic, oled_address << 1);
    soft_iic_stop(&oled_iic);
    return acknowledged;
}

static void oled_i2c_set_page(uint8 page, uint8 column)
{
    oled_i2c_write_command((uint8)(0xB0 | page));
    oled_i2c_write_command((uint8)(0x00 | (column & 0x0F)));
    oled_i2c_write_command((uint8)(0x10 | (column >> 4)));
}

static void oled_i2c_write_data(const uint8 *data, uint8 length)
{
    uint8 i;

    soft_iic_start(&oled_iic);
    soft_iic_send_data(&oled_iic, oled_address << 1);
    soft_iic_send_data(&oled_iic, 0x40);
    for (i = 0; i < length; i++)
    {
        soft_iic_send_data(&oled_iic, data[i]);
    }
    soft_iic_stop(&oled_iic);
}

static void oled_i2c_show_string(uint8 column, uint8 page, const char *text)
{
    uint8 data[OLED_I2C_WIDTH];
    uint8 length = 0;
    uint8 i;
    uint8 index;

    oled_i2c_set_page(page, column);
    while ((*text != '\0') && (column <= OLED_I2C_WIDTH - 6))
    {
        if ((*text < 0x20) || (*text > 0x7E))
        {
            index = 0;
        }
        else
        {
            index = (uint8)(*text - 0x20);
        }
        for (i = 0; i < 6; i++)
        {
            data[length + i] = ascii_font_6x8[index][i];
        }
        length += 6;
        column += 6;
        text++;
    }
    if (length)
    {
        oled_i2c_write_data(data, length);
    }
}

static void oled_i2c_clear(void)
{
    uint8 page;
    uint8 blank[OLED_I2C_WIDTH] = {0};

    for (page = 0; page < 8; page++)
    {
        oled_i2c_set_page(page, 0);
        oled_i2c_write_data(blank, OLED_I2C_WIDTH);
    }
}

uint8 oled_i2c_init(void)
{
    uint8 acknowledged;

    oled_address = OLED_I2C_ADDRESS_DEFAULT;
    soft_iic_init(&oled_iic, oled_address, OLED_I2C_DELAY,
                   OLED_I2C_SCL, OLED_I2C_SDA);
    oled_i2c_recover_bus();
    acknowledged = oled_i2c_probe();
    if (!acknowledged)
    {
        oled_address = OLED_I2C_ADDRESS_ALT;
        acknowledged = oled_i2c_probe();
    }

    oled_i2c_write_command(0xAE);
    oled_i2c_write_command(0xD5);
    oled_i2c_write_command(0x80);
    oled_i2c_write_command(0xA8);
    oled_i2c_write_command(0x3F);
    oled_i2c_write_command(0xD3);
    oled_i2c_write_command(0x00);
    oled_i2c_write_command(0x40);
    oled_i2c_write_command(0x8D);
    oled_i2c_write_command(0x14);
    oled_i2c_write_command(0x20);
    oled_i2c_write_command(0x02);
    oled_i2c_write_command(0xA1);
    oled_i2c_write_command(0xC8);
    oled_i2c_write_command(0xDA);
    oled_i2c_write_command(0x12);
    oled_i2c_write_command(0x81);
    oled_i2c_write_command(0xCF);
    oled_i2c_write_command(0xD9);
    oled_i2c_write_command(0xF1);
    oled_i2c_write_command(0xDB);
    oled_i2c_write_command(0x40);
    oled_i2c_write_command(0xA4);
    oled_i2c_write_command(0xA6);
    oled_i2c_write_command(0xAF);
    oled_i2c_clear();
    oled_i2c_show_string(0, 0, "LINE DIAG");
    return (uint8)((acknowledged ? 0x01 : 0x00) |
                   (oled_i2c_bus_state() << 1));
}

void oled_i2c_show_line_state(const volatile uint8 sensor[8], uint8 active_count,
                              int16 error, uint8 status)
{
    char sensor_text[11] = "S:00000000";
    char value_text[16];
    uint8 i;

    for (i = 0; i < OLED_LINE_SENSOR_COUNT; i++)
    {
        sensor_text[i + 2] = sensor[i] ? '1' : '0';
    }

    sprintf(value_text, "N:%u E:%+d   ", active_count, error);
    oled_i2c_show_string(0, 1, sensor_text);
    oled_i2c_show_string(0, 2, value_text);
    sprintf(value_text, "I:%02X PB2/PB3", status);
    oled_i2c_show_string(0, 3, value_text);
}

void oled_i2c_show_task_state(uint8 task, uint8 state, uint32 elapsed_ms,
                              uint8 active_count, int16 error)
{
    const char *mode_text;
    char state_text[22];
    char value_text[22];
    uint32 seconds = elapsed_ms / 1000;
    uint32 centiseconds = (elapsed_ms % 1000) / 10;

    if (state == 0)
    {
        mode_text = "READY";
    }
    else if (state == 1)
    {
        mode_text = "LEAVING A";
    }
    else if (state == 2)
    {
        mode_text = "RUNNING";
    }
    else if (state == 3)
    {
        mode_text = "DONE";
    }
    else if (state == 5)
    {
        mode_text = "BALL +50";
    }
    else if (state == 6)
    {
        mode_text = "BALL -50";
    }
    else if (state == 7)
    {
        mode_text = "BALL DONE";
    }
    else if (state == 8)
    {
        mode_text = "VISION LOST";
    }
    else if (state == 9)
    {
        mode_text = "TIMEOUT";
    }
    else
    {
        mode_text = "LINE LOST";
    }

    sprintf(state_text, "TASK%u %-11s", task, mode_text);
    oled_i2c_show_string(0, 0, state_text);
    sprintf(value_text, "TIME:%u.%02us    ", seconds, centiseconds);
    oled_i2c_show_string(0, 1, value_text);
    sprintf(value_text, "N:%u E:%+d       ", active_count, error);
    oled_i2c_show_string(0, 2, value_text);
    oled_i2c_show_string(0, 3, "SEL:A18 GO:A17  ");
}
