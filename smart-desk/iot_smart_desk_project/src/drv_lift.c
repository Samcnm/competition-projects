#include "drv_lift.h"
#include "stm32_i2c.h"

static lift_state_t g_lift_state = LIFT_STOP;

/***************************************************************
* 函数名称: lift_dev_init
* 说    明: 升降电机初始化（通过STM32 I2C控制）
* 参    数: 无
* 返 回 值: 无
***************************************************************/
void lift_dev_init(void)
{
    /* STM32 端负责 TB6612FNG 初始化，RK2206 无需额外操作 */
    printf("[LIFT] Motor control via STM32 I2C\n");
}


/***************************************************************
* 函数名称: lift_set_state
* 说    明: 控制升降电机状态（通过I2C发给STM32）
* 参    数: lift_state_t state LIFT_STOP：停止 LIFT_RISE：上升 LIFT_DOWN：下降
* 返 回 值: 无
***************************************************************/
void lift_set_state(lift_state_t state)
{
    if (state == g_lift_state)
    {
        return;
    }

    if (state == LIFT_RISE)
    {
        stm32_i2c_send_motor_cmd(MOTOR_UP);
        printf("[LIFT] Rise (forward)\n");
    }
    else if (state == LIFT_DOWN)
    {
        stm32_i2c_send_motor_cmd(MOTOR_DOWN);
        printf("[LIFT] Down (reverse)\n");
    }
    else
    {
        stm32_i2c_send_motor_cmd(MOTOR_STOP);
        printf("[LIFT] Stop\n");
    }

    g_lift_state = state;
}

lift_state_t get_lift_state(void)
{
    return g_lift_state;
}