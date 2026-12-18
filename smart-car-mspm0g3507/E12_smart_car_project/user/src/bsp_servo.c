#include "bsp_servo.h"

#define SERVO_PWM_CHANNEL (PWM_TIM_G7_CH1_A27)
#define SERVO_PWM_FREQ    (50U)

static uint32 servo_pulse_to_duty(uint16 pulse_us)
{
    return ((uint32)pulse_us * PWM_DUTY_MAX) / 20000U;
}

void servo_init(void)
{
    pwm_init(SERVO_PWM_CHANNEL, SERVO_PWM_FREQ,
             servo_pulse_to_duty(SERVO_PULSE_CENTER_US));
}

void servo_set_pulse_us(uint16 pulse_us)
{
    if (pulse_us < SERVO_PULSE_MIN_US)
    {
        pulse_us = SERVO_PULSE_MIN_US;
    }
    if (pulse_us > SERVO_PULSE_MAX_US)
    {
        pulse_us = SERVO_PULSE_MAX_US;
    }
    pwm_set_duty(SERVO_PWM_CHANNEL, servo_pulse_to_duty(pulse_us));
}

void servo_center(void)
{
    servo_set_pulse_us(SERVO_PULSE_CENTER_US);
}
