#include "bsp_motor.h"

/* 地猛星拓展板 V2.0：TB6612 控制信号 */
#define MOTOR_PWM_FREQ       (20000U)
#define MOTOR_LEFT_PWM       (PWM_TIM_A0_CH3_A12)
#define MOTOR_RIGHT_PWM      (PWM_TIM_G0_CH1_A13)
#define MOTOR_STBY           (B24)

#define MOTOR_LEFT_IN1       (A8)
#define MOTOR_LEFT_IN2       (A9)
#define MOTOR_RIGHT_IN1      (B18)
#define MOTOR_RIGHT_IN2      (A7)

static uint32 motor_abs_speed (int16 speed)
{
    if (speed < 0)
    {
        return (uint32)(-speed);
    }
    return (uint32)speed;
}

static void motor_left_direction (int16 speed)
{
    if (speed > 0)
    {
        gpio_set_level(MOTOR_LEFT_IN1, 1);
        gpio_set_level(MOTOR_LEFT_IN2, 0);
    }
    else if (speed < 0)
    {
        gpio_set_level(MOTOR_LEFT_IN1, 0);
        gpio_set_level(MOTOR_LEFT_IN2, 1);
    }
    else
    {
        gpio_set_level(MOTOR_LEFT_IN1, 0);
        gpio_set_level(MOTOR_LEFT_IN2, 0);
    }
}

static void motor_right_direction (int16 speed)
{
    if (speed > 0)
    {
        gpio_set_level(MOTOR_RIGHT_IN1, 0);
        gpio_set_level(MOTOR_RIGHT_IN2, 1);
    }
    else if (speed < 0)
    {
        gpio_set_level(MOTOR_RIGHT_IN1, 1);
        gpio_set_level(MOTOR_RIGHT_IN2, 0);
    }
    else
    {
        gpio_set_level(MOTOR_RIGHT_IN1, 0);
        gpio_set_level(MOTOR_RIGHT_IN2, 0);
    }
}

void motor_init (void)
{
    gpio_init(MOTOR_LEFT_IN1, GPO, 0, GPO_PUSH_PULL);
    gpio_init(MOTOR_LEFT_IN2, GPO, 0, GPO_PUSH_PULL);
    gpio_init(MOTOR_RIGHT_IN1, GPO, 0, GPO_PUSH_PULL);
    gpio_init(MOTOR_RIGHT_IN2, GPO, 0, GPO_PUSH_PULL);
    gpio_init(MOTOR_STBY, GPO, 1, GPO_PUSH_PULL);

    pwm_init(MOTOR_LEFT_PWM, MOTOR_PWM_FREQ, 0);
    pwm_init(MOTOR_RIGHT_PWM, MOTOR_PWM_FREQ, 0);
    motor_stop();
}

void motor_left_set (int16 speed)
{
    if (speed > MOTOR_SPEED_MAX)
    {
        speed = MOTOR_SPEED_MAX;
    }
    if (speed < -MOTOR_SPEED_MAX)
    {
        speed = -MOTOR_SPEED_MAX;
    }

    gpio_set_level(MOTOR_STBY, 1);
    motor_left_direction(speed);
    pwm_set_duty(MOTOR_LEFT_PWM, motor_abs_speed(speed));
}

void motor_right_set (int16 speed)
{
    if (speed > MOTOR_SPEED_MAX)
    {
        speed = MOTOR_SPEED_MAX;
    }
    if (speed < -MOTOR_SPEED_MAX)
    {
        speed = -MOTOR_SPEED_MAX;
    }

    gpio_set_level(MOTOR_STBY, 1);
    motor_right_direction(speed);
    pwm_set_duty(MOTOR_RIGHT_PWM, motor_abs_speed(speed));
}

void motor_stop (void)
{
    pwm_set_duty(MOTOR_LEFT_PWM, 0);
    pwm_set_duty(MOTOR_RIGHT_PWM, 0);
    motor_left_direction(0);
    motor_right_direction(0);
    gpio_set_level(MOTOR_STBY, 0);
}
