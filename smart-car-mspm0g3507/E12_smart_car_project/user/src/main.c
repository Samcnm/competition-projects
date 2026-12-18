#include "zf_common_headfile.h"
#include "bsp_encoder.h"
#include "bsp_gray.h"
#include "bsp_motor.h"
#include "bsp_oled_i2c.h"
#include "bsp_servo.h"
#include "bsp_vision_uart.h"

#define SPEED_SAMPLE_MS       (100)
#define SPEED_SAMPLE_FACTOR   (1000 / SPEED_SAMPLE_MS)
#define SPEED_LEFT_DELTA_LIMIT  (800)
#define SPEED_RIGHT_DELTA_LIMIT (800)
#define SPEED_FILTER_DIV      (4)
#define SPEED_LEFT_SCALE_DIV   (1)
#define SPEED_RIGHT_SCALE_DIV  (1)
#define OPEN_LOOP_PWM         (5000)
#define OPEN_LOOP_WAIT_TICKS  (20)
#define OPEN_LOOP_RUN_TICKS   (50)
#define OPEN_LOOP_SETTLE_TICKS (10)
#define CLOSED_LOOP_WAIT_TICKS (10)
#define CLOSED_LOOP_RUN_TICKS  (100)
#define CLOSED_LOOP_WARMUP_TICKS (5)
#define MOTOR_TEST_KEY_PIN     (A12)
#define MOTOR_TEST_ARM_TICKS   (5)
#define KEY_POWER_DIAGNOSTIC   (0)
#define MOTOR_OUTPUT_DIAGNOSTIC (0)
#define MOTOR_OUTPUT_TEST_PWM  (5000)
#define MOTOR_OUTPUT_RUN_TICKS (30)
#define RIGHT_ENCODER_ISOLATION_TEST (0)
#define ENCODER_PWM_DIAGNOSTIC (0)
#define PWM_SCAN_DIAGNOSTIC    (0)
#define PWM_SCAN_LEVEL_TICKS   (80)
#define LINE_SENSOR_DIAGNOSTIC (0)
#define LINE_FOLLOW_TEST       (1)
#define OLED_REFRESH_DIV       (5)

/* Contest requirements 2 to 6 are named TASK1 to TASK5 in this project. */
#define TASK_START_KEY_PIN        (A17)
#define TASK_SELECT_KEY_PIN       (A18)
#define TASK_BUTTON_SCAN_MS       (20)
#define TASK_BUTTON_DEBOUNCE_TICKS (3)
#define TASK_BUTTON_LONG_TICKS    (40)
#define TASK_COUNT                (5)

/* TASK1: requirement 2, clockwise one-lap line following with A-point stop. */
#define TASK2_MARKER_ACTIVE_MIN   (7)
#define TASK2_MARKER_CONFIRM_MS   (35)
#define TASK45_MARKER_ACTIVE_MIN  (4)
#define TASK2_LOST_STOP_MS        (250)
#define TASK2_READY_OLED_REFRESH_MS (1500)
#define TASK2_PRINT_REFRESH_MS    (500)
#define TASK2_BASE_LEFT_PWM        (8000)
#define TASK2_BASE_RIGHT_PWM       (8200)
#define TASK3_BASE_LEFT_PWM        (6000)
#define TASK3_BASE_RIGHT_PWM       (6200)
#define TASK4_BASE_LEFT_PWM        (6000)
#define TASK4_BASE_RIGHT_PWM       (6200)
#define TASK3_START_LEFT_PWM       (3600)
#define TASK3_START_RIGHT_PWM      (3800)
#define TASK3_SOFT_START_MS        (800U)
#define TASK2_TURN_PWM_PER_ERROR   (90)
#define TASK2_PWM_MIN              (3200)
#define TASK2_PWM_MAX              (9000)
#define TASK1_SLOW_LEFT_PWM        (6200)
#define TASK1_SLOW_RIGHT_PWM       (6400)
#define TASK1_ENCODER_COUNTS_PER_METER (9200)
#define TASK1_TRACK_LENGTH_MM      (6142)
#define TASK1_DECEL_START_MM       (5357)
#define TASK1_STOP_ARM_MM          (5900)
#define TASK1_STOP_ACTIVE_MIN      (4)

/* TASK3..TASK5: line following with closed-loop ball positioning. */
#define TASK3_AB_FINISH_MM          (1550)
#define TASK3_MAX_RUNTIME_MS        (8000U)
#define TASK_DRIVE_CENTER_TOLERANCE_MM (10)
#define TASK4_FINISH_HOLD_MS        (400U)
#define TASK5_TARGET_LIMIT_MM       (110)
#define TASK_RUNNING_OLED_REFRESH_MS (10000)

/* Ground line-following tune. */
#define LINE_LOOP_DELAY_MS      (20)
#define LINE_SPEED_SAMPLE_MS    (110)
#define LINE_BASE_SPEED_CPS     (1600)
#define LINE_TURN_GAIN_NUM      (32)
#define LINE_TURN_GAIN_DEN      (1)
#define LINE_TARGET_MIN_CPS     (800)
#define LINE_TARGET_MAX_CPS     (2700)
#define LINE_LOST_STOP_TICKS    (3)
#define LINE_PRINT_DIV          (5)

#define VISION_SERVO_TEST       (0)
#define VISION_SERVO_MOCK       (0)
#define VISION_UART_LOOPBACK_TEST (0)
#define VISION_UART_INTERNAL_LOOPBACK_TEST (0)
#define VISION_H3_UART_TTL_TEST (0)
#define VISION_CONTROL_PERIOD_MS (20)
#define VISION_UART_FRAME_PERIOD_MS (40)
#define VISION_POSITION_TIMEOUT_MS (100)
#define VISION_FAILSAFE_TIMEOUT_MS (300)
#define VISION_INVALID_HOLD_MS   (120)
#define VISION_SERVO_DIRECTION  (1)
#define VISION_SERVO_KP_NUM     (10)
#define VISION_SERVO_KD_NUM     (4)
#define VISION_SERVO_KD_DEN     (1)
#define VISION_SERVO_MAX_CORRECTION_US (650)
#define VISION_SERVO_SLEW_US_PER_FRAME (40)
#define VISION_SERVO_FINE_ERROR_MM (30)
#define VISION_SERVO_FINE_KP_NUM  (8)
#define VISION_SERVO_FINE_MAX_CORRECTION_US (250)
#define VISION_SERVO_FINE_SLEW_US_PER_FRAME (15)

/* Contest requirement 3: project TASK2, stationary ball positioning. */
#define BALL_TASK_TARGET_POSITIVE_MM (50)
#define BALL_TASK_TARGET_NEGATIVE_MM (-50)
#define BALL_TASK_START_TOLERANCE_MM (5)
#define BALL_TASK_STABLE_TOLERANCE_MM (8)
#define BALL_TASK_STABLE_HOLD_MS     (400)
#define BALL_TASK_MAX_RUNTIME_MS     (0U)
#define BALL_TASK_NO_MOTION_DELTA_MM (3)
#define BALL_TASK_NO_MOTION_WAIT_MS  (120)
#define BALL_TASK_BOOST_RAMP_UP_US_PER_FRAME (25)
#define BALL_TASK_BOOST_RAMP_DOWN_US_PER_FRAME (20)
#define BALL_TASK_BOOST_MAX_US       (550)

/* Conservative forward-only P controller for the first closed-loop test. */
#define SPEED_P_GAIN_NUM        (2)
#define SPEED_P_GAIN_DEN        (1)
#define SPEED_PWM_STEP_MAX      (100)
#define SPEED_PWM_MIN           (3000)
#define SPEED_PWM_MAX           (7000)
/* Positive value compensates a vehicle that drifts right. */
#define SPEED_STEER_TRIM_CPS    (45)

volatile uint32 debug_tick = 0;
volatile uint32 debug_value = 0;
volatile uint32 debug_stage = 0;
volatile uint32 debug_reset_cause = 0;
volatile uint32 debug_fault_code = 0;
volatile uint32 debug_nmi_raw = 0;
volatile uint32 debug_nmi_index = 0;

volatile int32 speed_left_cps = 0;
volatile int32 speed_right_cps = 0;
volatile int32 speed_target_cps = 0;
volatile int32 speed_left_target_cps = 0;
volatile int32 speed_right_target_cps = 0;
volatile int32 speed_left_delta = 0;
volatile int32 speed_right_delta = 0;
volatile int32 speed_left_raw_delta = 0;
volatile int32 speed_right_raw_delta = 0;
volatile int16 control_left_pwm = 0;
volatile int16 control_right_pwm = 0;
volatile uint32 motor_test_phase = 0;
volatile uint32 motor_test_tick = 0;
volatile uint32 motor_test_armed = 0;
volatile uint32 motor_test_key_held = 0;
volatile uint32 motor_test_key_level = 1;
volatile uint32 key1_level = 1;
volatile uint32 key2_level = 1;

typedef struct
{
    volatile uint8 stable_level;
    uint8 candidate_level;
    uint8 candidate_ticks;
    volatile uint16 held_ticks;
    volatile uint8 short_press_event;
    volatile uint8 long_press_event;
} task_button_struct;

static task_button_struct task_start_button = {1, 1, 0, 0, 0, 0};
static task_button_struct task_select_button = {1, 1, 0, 0, 0, 0};

static int32 open_loop_left_sum = 0;
static int32 open_loop_right_sum = 0;
static uint32 open_loop_samples = 0;
static uint32 closed_loop_warmup_tick = 0;

static void task_button_sample (task_button_struct *button, gpio_pin_enum pin)
{
    uint8 raw_level = gpio_get_level(pin);

    if (raw_level == button->candidate_level)
    {
        if (button->candidate_ticks < TASK_BUTTON_DEBOUNCE_TICKS)
        {
            button->candidate_ticks++;
        }
    }
    else
    {
        button->candidate_level = raw_level;
        button->candidate_ticks = 1;
    }

    if ((button->candidate_ticks >= TASK_BUTTON_DEBOUNCE_TICKS) &&
        (button->stable_level != button->candidate_level))
    {
        button->stable_level = button->candidate_level;
        if (button->stable_level == 0)
        {
            button->held_ticks = 0;
        }
        else
        {
            if (button->held_ticks < TASK_BUTTON_LONG_TICKS)
            {
                button->short_press_event = 1;
            }
            button->held_ticks = 0;
        }
    }

    if (button->stable_level == 0)
    {
        if (button->held_ticks < TASK_BUTTON_LONG_TICKS)
        {
            button->held_ticks++;
            if (button->held_ticks == TASK_BUTTON_LONG_TICKS)
            {
                button->long_press_event = 1;
            }
        }
    }
}

static void task_button_tick_callback (uint32 event, void *ptr)
{
    (void)event;
    (void)ptr;

    task_button_sample(&task_start_button, TASK_START_KEY_PIN);
    task_button_sample(&task_select_button, TASK_SELECT_KEY_PIN);
}

static uint8 task_button_take_short_press (task_button_struct *button)
{
    uint8 event = button->short_press_event;
    button->short_press_event = 0;
    return event;
}

static uint8 task_button_take_long_press (task_button_struct *button)
{
    uint8 event = button->long_press_event;
    button->long_press_event = 0;
    return event;
}

static int16 pwm_forward_clamp (int32 pwm)
{
    if (pwm < SPEED_PWM_MIN)
    {
        return SPEED_PWM_MIN;
    }
    if (pwm > SPEED_PWM_MAX)
    {
        return SPEED_PWM_MAX;
    }
    return (int16)pwm;
}

static int16 pwm_step_limit (int16 current, int16 target)
{
    if (target > current + SPEED_PWM_STEP_MAX)
    {
        return current + SPEED_PWM_STEP_MAX;
    }
    if (target < current - SPEED_PWM_STEP_MAX)
    {
        return current - SPEED_PWM_STEP_MAX;
    }
    return target;
}

static int16 task2_pwm_clamp (int32 pwm)
{
    if (pwm < TASK2_PWM_MIN)
    {
        return TASK2_PWM_MIN;
    }
    if (pwm > TASK2_PWM_MAX)
    {
        return TASK2_PWM_MAX;
    }
    return (int16)pwm;
}

static uint32 task1_encoder_average_count (int32 left_start, int32 right_start)
{
    int32 left_delta = encoder_left_count - left_start;
    int32 right_delta = encoder_right_count - right_start;
    uint32 average_count;

    if (left_delta < 0)
    {
        left_delta = -left_delta;
    }
    if (right_delta < 0)
    {
        right_delta = -right_delta;
    }
    average_count = ((uint32)left_delta + (uint32)right_delta) / 2;
    return average_count;
}

static uint32 task1_encoder_distance_mm (int32 left_start, int32 right_start)
{
    return task1_encoder_average_count(left_start, right_start) * 1000 /
           TASK1_ENCODER_COUNTS_PER_METER;
}

static int32 speed_target_clamp (int32 target)
{
    if (target < LINE_TARGET_MIN_CPS)
    {
        return LINE_TARGET_MIN_CPS;
    }
    if (target > LINE_TARGET_MAX_CPS)
    {
        return LINE_TARGET_MAX_CPS;
    }
    return target;
}

static int32 speed_delta_filter (int32 raw_delta, int32 previous_speed,
                                 int32 delta_limit, int32 scale_div,
                                 int32 sample_factor)
{
    int32 raw_speed;

    /* Motor-stop interference can look like tens of false encoder edges. */
    if ((raw_delta > delta_limit) || (raw_delta < -delta_limit))
    {
        raw_delta = 0;
    }

    raw_speed = raw_delta * sample_factor / scale_div;
    return (previous_speed * (SPEED_FILTER_DIV - 1) + raw_speed) / SPEED_FILTER_DIV;
}

static void speed_measure_update_period (int32 *last_left_count, int32 *last_right_count,
                                         uint32 sample_ms)
{
    int32 current_left_count;
    int32 current_right_count;
    int32 sample_factor;

    if (sample_ms == 0)
    {
        sample_ms = 1;
    }
    sample_factor = 1000 / (int32)sample_ms;
    if (sample_factor == 0)
    {
        sample_factor = 1;
    }

    current_left_count = encoder_left_count;
    current_right_count = encoder_right_count;
    speed_left_raw_delta = current_left_count - *last_left_count;
    speed_right_raw_delta = current_right_count - *last_right_count;
    *last_left_count = current_left_count;
    *last_right_count = current_right_count;
    speed_left_cps = speed_delta_filter(speed_left_raw_delta, speed_left_cps,
                                        SPEED_LEFT_DELTA_LIMIT, SPEED_LEFT_SCALE_DIV,
                                        sample_factor);

    speed_right_cps = speed_delta_filter(speed_right_raw_delta, speed_right_cps,
                                         SPEED_RIGHT_DELTA_LIMIT, SPEED_RIGHT_SCALE_DIV,
                                         sample_factor);
    speed_left_delta = speed_left_cps / sample_factor;
    speed_right_delta = speed_right_cps / sample_factor;
}

static void speed_measure_update (int32 *last_left_count, int32 *last_right_count)
{
    speed_measure_update_period(last_left_count, last_right_count, SPEED_SAMPLE_MS);
}

static void speed_measure_rebase (int32 *last_left_count, int32 *last_right_count)
{
    *last_left_count = encoder_left_count;
    *last_right_count = encoder_right_count;
    speed_left_cps = 0;
    speed_right_cps = 0;
    speed_left_target_cps = 0;
    speed_right_target_cps = 0;
    speed_left_delta = 0;
    speed_right_delta = 0;
    speed_left_raw_delta = 0;
    speed_right_raw_delta = 0;
}

static void speed_test_print (void)
{
    printf("speed: phase=%d armed=%d key=%d held=%d pwm=%d,%d target=%d/%d L=%d d=%d raw=%d R=%d d=%d raw=%d\r\n",
           motor_test_phase, motor_test_armed, motor_test_key_level, motor_test_key_held,
           control_left_pwm, control_right_pwm,
           speed_left_target_cps, speed_right_target_cps, speed_left_cps, speed_left_delta,
           speed_left_raw_delta, speed_right_cps, speed_right_delta, speed_right_raw_delta);
}

static void speed_closed_loop_update_targets (int32 left_target, int32 right_target)
{
    int32 left_error;
    int32 right_error;
    int16 left_target_pwm;
    int16 right_target_pwm;

    speed_left_target_cps = left_target;
    speed_right_target_cps = right_target;
    left_error = speed_left_target_cps - speed_left_cps;
    right_error = speed_right_target_cps - speed_right_cps;

    left_target_pwm = pwm_forward_clamp(OPEN_LOOP_PWM
                                      + left_error * SPEED_P_GAIN_NUM / SPEED_P_GAIN_DEN);
    right_target_pwm = pwm_forward_clamp(OPEN_LOOP_PWM
                                       + right_error * SPEED_P_GAIN_NUM / SPEED_P_GAIN_DEN);
    control_left_pwm = pwm_step_limit(control_left_pwm, left_target_pwm);
    control_right_pwm = pwm_step_limit(control_right_pwm, right_target_pwm);
    motor_left_set(control_left_pwm);
    motor_right_set(control_right_pwm);
}

static void speed_closed_loop_update (void)
{
    speed_closed_loop_update_targets(speed_target_cps - SPEED_STEER_TRIM_CPS,
                                     speed_target_cps + SPEED_STEER_TRIM_CPS);
}

#if VISION_SERVO_TEST || LINE_FOLLOW_TEST
static uint16 vision_servo_clamp_pulse(int32 pulse_us)
{
    if (pulse_us < SERVO_PULSE_MIN_US)
    {
        return SERVO_PULSE_MIN_US;
    }
    if (pulse_us > SERVO_PULSE_MAX_US)
    {
        return SERVO_PULSE_MAX_US;
    }
    return (uint16)pulse_us;
}

typedef struct
{
    uint32 last_frame_count;
    uint32 last_invalid_frame_count;
    int32 filtered_x_mm;
    int32 previous_x_mm;
    int32 motion_reference_x_mm;
    uint16 servo_pulse_us;
    uint16 invalid_duration_ms;
    uint16 no_motion_ms;
    uint16 drive_boost_us;
    uint8 filter_initialized;
    uint8 updated_this_call;
} vision_balance_controller_struct;

static void vision_balance_reset(vision_balance_controller_struct *controller)
{
    controller->last_frame_count = 0;
    controller->last_invalid_frame_count = 0;
    controller->filtered_x_mm = 0;
    controller->previous_x_mm = 0;
    controller->motion_reference_x_mm = 0;
    controller->servo_pulse_us = SERVO_PULSE_CENTER_US;
    controller->invalid_duration_ms = 0;
    controller->no_motion_ms = 0;
    controller->drive_boost_us = 0;
    controller->filter_initialized = 0;
    controller->updated_this_call = 0;
    servo_center();
}

static uint8 vision_balance_update(vision_balance_controller_struct *controller,
                                   const vision_uart_data_struct *vision_data,
                                   int16 target_x_mm)
{
    int32 velocity_mm_s;
    int32 error_mm;
    int32 correction_us;
    int32 motion_delta_mm;
    int32 control_kp;
    int32 correction_limit_us;
    uint16 slew_limit_us;
    uint8 new_frame;

    controller->updated_this_call = 0;

    if (vision_data->age_ms > VISION_POSITION_TIMEOUT_MS)
    {
        controller->filter_initialized = 0;
        controller->servo_pulse_us = SERVO_PULSE_CENTER_US;
        servo_center();
        return 0;
    }

    if (!vision_data->valid)
    {
        if (vision_data->received_frames != controller->last_invalid_frame_count)
        {
            controller->last_invalid_frame_count = vision_data->received_frames;
            controller->invalid_duration_ms += VISION_UART_FRAME_PERIOD_MS;
        }
        if (controller->invalid_duration_ms > VISION_INVALID_HOLD_MS)
        {
            controller->filter_initialized = 0;
            controller->servo_pulse_us = SERVO_PULSE_CENTER_US;
            servo_center();
        }
        return 0;
    }

    controller->invalid_duration_ms = 0;
    controller->last_invalid_frame_count = vision_data->received_frames;

    new_frame = vision_data->received_frames != controller->last_frame_count;
    if (new_frame)
    {
        controller->last_frame_count = vision_data->received_frames;
        if (!controller->filter_initialized)
        {
            controller->filtered_x_mm = vision_data->x_mm;
            controller->previous_x_mm = controller->filtered_x_mm;
            controller->motion_reference_x_mm = controller->filtered_x_mm;
            controller->filter_initialized = 1;
        }
        else
        {
            controller->filtered_x_mm =
                (controller->filtered_x_mm + vision_data->x_mm) / 2;
        }

        velocity_mm_s = (controller->filtered_x_mm - controller->previous_x_mm) *
                        1000 / VISION_UART_FRAME_PERIOD_MS;
        controller->previous_x_mm = controller->filtered_x_mm;
        controller->updated_this_call = 1;
    }
    else
    {
        velocity_mm_s = 0;
        if (!controller->filter_initialized)
        {
            return 0;
        }
    }
    error_mm = (int32)target_x_mm - controller->filtered_x_mm;
    motion_delta_mm = controller->filtered_x_mm - controller->motion_reference_x_mm;
    if (motion_delta_mm < 0)
    {
        motion_delta_mm = -motion_delta_mm;
    }

    if (!new_frame)
    {
        motion_delta_mm = 0;
    }
    else if ((error_mm >= -BALL_TASK_STABLE_TOLERANCE_MM) &&
             (error_mm <= BALL_TASK_STABLE_TOLERANCE_MM))
    {
        controller->no_motion_ms = 0;
        controller->drive_boost_us = 0;
        controller->motion_reference_x_mm = controller->filtered_x_mm;
    }
    else if (motion_delta_mm >= BALL_TASK_NO_MOTION_DELTA_MM)
    {
        controller->no_motion_ms = 0;
        if (controller->drive_boost_us > BALL_TASK_BOOST_RAMP_DOWN_US_PER_FRAME)
        {
            controller->drive_boost_us -= BALL_TASK_BOOST_RAMP_DOWN_US_PER_FRAME;
        }
        else
        {
            controller->drive_boost_us = 0;
        }
        controller->motion_reference_x_mm = controller->filtered_x_mm;
    }
    else
    {
        if (controller->no_motion_ms < BALL_TASK_NO_MOTION_WAIT_MS)
        {
            controller->no_motion_ms += VISION_UART_FRAME_PERIOD_MS;
        }
        if ((controller->no_motion_ms >= BALL_TASK_NO_MOTION_WAIT_MS) &&
            (controller->drive_boost_us < BALL_TASK_BOOST_MAX_US))
        {
            controller->drive_boost_us += BALL_TASK_BOOST_RAMP_UP_US_PER_FRAME;
            if (controller->drive_boost_us > BALL_TASK_BOOST_MAX_US)
            {
                controller->drive_boost_us = BALL_TASK_BOOST_MAX_US;
            }
        }
    }

    control_kp = VISION_SERVO_KP_NUM;
    correction_limit_us = VISION_SERVO_MAX_CORRECTION_US;
    slew_limit_us = VISION_SERVO_SLEW_US_PER_FRAME;
    if ((error_mm >= -VISION_SERVO_FINE_ERROR_MM) &&
        (error_mm <= VISION_SERVO_FINE_ERROR_MM))
    {
        control_kp = VISION_SERVO_FINE_KP_NUM;
        correction_limit_us = VISION_SERVO_FINE_MAX_CORRECTION_US;
        slew_limit_us = VISION_SERVO_FINE_SLEW_US_PER_FRAME;
    }

    correction_us = control_kp * error_mm -
                    VISION_SERVO_KD_NUM * velocity_mm_s / VISION_SERVO_KD_DEN;
    if (error_mm > 0)
    {
        correction_us += controller->drive_boost_us;
    }
    else if (error_mm < 0)
    {
        correction_us -= controller->drive_boost_us;
    }
    correction_us *= VISION_SERVO_DIRECTION;
    if (correction_us > correction_limit_us)
    {
        correction_us = correction_limit_us;
    }
    if (correction_us < -correction_limit_us)
    {
        correction_us = -correction_limit_us;
    }

    correction_us = vision_servo_clamp_pulse(SERVO_PULSE_CENTER_US + correction_us);
    if (correction_us > controller->servo_pulse_us + slew_limit_us)
    {
        controller->servo_pulse_us += slew_limit_us;
    }
    else if (correction_us + slew_limit_us < controller->servo_pulse_us)
    {
        controller->servo_pulse_us -= slew_limit_us;
    }
    else
    {
        controller->servo_pulse_us = (uint16)correction_us;
    }
    servo_set_pulse_us(controller->servo_pulse_us);
    return 1;
}
#endif

void NMI_Handler (void)
{
    debug_fault_code = 1;
    debug_nmi_raw = SYSCTL->SOCLOCK.NMIRIS;
    debug_nmi_index = (uint32)DL_SYSCTL_getPendingNonMaskableInterrupt();

    while (true)
    {
    }
}

void HardFault_Handler (void)
{
    debug_fault_code = 2;

    while (true)
    {
    }
}

int main (void)
{
    debug_stage = 1;
    debug_reset_cause = (uint32)DL_SYSCTL_getResetCause();

    clock_init(SYSTEM_CLOCK_80M);
    debug_stage = 2;

    debug_init();
    debug_stage = 3;
    printf("boot: uart ready reset=0x%08X\r\n", debug_reset_cause);

#if KEY_POWER_DIAGNOSTIC
    printf("key/power diagnostic: motors are not initialized\r\n");
    while (true)
    {
        key1_level = gpio_get_level(A12);
        key2_level = gpio_get_level(A13);
        debug_tick++;
        printf("key diag: K1=%d K2=%d reset=0x%08X\r\n",
               key1_level, key2_level, debug_reset_cause);
        system_delay_ms(200);
    }
#endif

    motor_init();
    motor_stop();
    debug_stage = 4;
    printf("boot: motor ready\r\n");

#if MOTOR_OUTPUT_DIAGNOSTIC
    uint32 output_diag_state = 0;
    uint32 output_diag_tick = 0;

    printf("motor output diagnostic: new board, lift wheels\r\n");
    printf("auto test: wait -> left 3 s -> stop -> right 3 s\r\n");

    while (true)
    {
        debug_tick++;

        if (output_diag_state == 0)
        {
            motor_stop();
            if (++output_diag_tick >= 20)
            {
                output_diag_state = 1;
                output_diag_tick = 0;
                motor_test_phase = 11;
                control_left_pwm = MOTOR_OUTPUT_TEST_PWM;
                control_right_pwm = 0;
                motor_left_set(MOTOR_OUTPUT_TEST_PWM);
                printf("motor diag: LEFT running\r\n");
            }
        }
        else if (output_diag_state == 1)
        {
            if (++output_diag_tick >= MOTOR_OUTPUT_RUN_TICKS)
            {
                motor_stop();
                control_left_pwm = 0;
                output_diag_state = 2;
                motor_test_phase = 12;
                printf("motor diag: LEFT done; waiting 1 s\r\n");
            }
        }
        else if (output_diag_state == 2)
        {
            motor_stop();
            if (++output_diag_tick >= 10)
            {
                output_diag_state = 3;
                output_diag_tick = 0;
                motor_test_phase = 13;
                printf("motor diag: RIGHT running\r\n");
                control_left_pwm = 0;
                control_right_pwm = MOTOR_OUTPUT_TEST_PWM;
                motor_right_set(MOTOR_OUTPUT_TEST_PWM);
            }
        }
        else if (output_diag_state == 3)
        {
            if (++output_diag_tick >= MOTOR_OUTPUT_RUN_TICKS)
            {
                motor_stop();
                control_right_pwm = 0;
                output_diag_state = 5;
                printf("motor diag: RIGHT done; test complete\r\n");
            }
        }
        else
        {
            motor_stop();
        }

        system_delay_ms(SPEED_SAMPLE_MS);
    }
#endif

    encoder_init();
    debug_stage = 5;
    printf("boot: encoder ready\r\n");

#if VISION_SERVO_TEST
    {
        vision_uart_data_struct vision_data;
        uint32 last_frame_count = 0;
        uint32 vision_loop_count = 0;
        uint32 mock_time_ms = 0;
        uint32 loopback_time_ms = 0;
        uint32 ttl_test_time_ms = 0;
        int32 filtered_x_mm = 0;
        int32 previous_x_mm = 0;
        uint16 servo_pulse_us = SERVO_PULSE_CENTER_US;
        uint8 filter_initialized = 0;

        vision_uart_init();
#if VISION_UART_INTERNAL_LOOPBACK_TEST
        vision_uart_set_internal_loopback(1);
#endif
        servo_init();
        servo_center();
        printf("vision servo test: UART0 PA28/PA31, servo PA27\r\n");
        printf("vision frame: AA 55 seq valid x_mm_lo x_mm_hi confidence crc8\r\n");
#if VISION_UART_LOOPBACK_TEST
        printf("vision UART loopback: jumper H3 PA28 to PA31\r\n");
#endif
#if VISION_UART_INTERNAL_LOOPBACK_TEST
        printf("vision UART internal loopback: jumper not required\r\n");
#endif
#if VISION_H3_UART_TTL_TEST
        printf("H3 UART TTL test: PA28 TX, PA31 RX, 115200\r\n");
#endif

        while (true)
        {
            int32 velocity_mm_s = 0;
            int32 error_mm = 0;
            int32 correction_us = 0;
            uint8 controller_state = 0;

#if VISION_SERVO_MOCK
            {
                uint32 phase_ms = mock_time_ms % 2000U;
                int16 mock_x_mm;

                if (phase_ms < 1000U)
                {
                    mock_x_mm = (int16)(-50 + (int32)phase_ms / 10);
                }
                else
                {
                    mock_x_mm = (int16)(50 - (int32)(phase_ms - 1000U) / 10);
                }
                vision_uart_mock_publish((uint8)(mock_time_ms / 20U), 1,
                                         mock_x_mm, 90);
                mock_time_ms += VISION_CONTROL_PERIOD_MS;
            }
#endif

#if VISION_UART_LOOPBACK_TEST
            if (loopback_time_ms >= 40U)
            {
                vision_uart_send_test_frame((uint8)(vision_loop_count / 2U), 1,
                                            -50, 90);
                loopback_time_ms = 0;
            }
            loopback_time_ms += VISION_CONTROL_PERIOD_MS;
#endif

#if VISION_H3_UART_TTL_TEST
            if (ttl_test_time_ms >= 500U)
            {
                vision_uart_send_test_frame((uint8)(vision_loop_count / 25U), 1,
                                            -50, 90);
                ttl_test_time_ms = 0;
            }
            ttl_test_time_ms += VISION_CONTROL_PERIOD_MS;
#endif

            vision_uart_process();
            vision_uart_get_latest(&vision_data);

            if (vision_data.received_frames != last_frame_count)
            {
                last_frame_count = vision_data.received_frames;
                if (vision_data.valid)
                {
                    if (!filter_initialized)
                    {
                        filtered_x_mm = vision_data.x_mm;
                        previous_x_mm = filtered_x_mm;
                        filter_initialized = 1;
                    }
                    else
                    {
                        filtered_x_mm = (filtered_x_mm * 3 + vision_data.x_mm) / 4;
                        velocity_mm_s = (filtered_x_mm - previous_x_mm) * 1000 /
                                        VISION_CONTROL_PERIOD_MS;
                        previous_x_mm = filtered_x_mm;
                    }

                    error_mm = -filtered_x_mm;
                    correction_us = VISION_SERVO_DIRECTION *
                        (VISION_SERVO_KP_NUM * error_mm -
                         VISION_SERVO_KD_NUM * velocity_mm_s / VISION_SERVO_KD_DEN);
                    if (correction_us > VISION_SERVO_MAX_CORRECTION_US)
                    {
                        correction_us = VISION_SERVO_MAX_CORRECTION_US;
                    }
                    if (correction_us < -VISION_SERVO_MAX_CORRECTION_US)
                    {
                        correction_us = -VISION_SERVO_MAX_CORRECTION_US;
                    }
                    servo_pulse_us = vision_servo_clamp_pulse(
                        SERVO_PULSE_CENTER_US + correction_us);
                    servo_set_pulse_us(servo_pulse_us);
                }
            }

            if (vision_data.valid && vision_data.age_ms <= VISION_POSITION_TIMEOUT_MS)
            {
                controller_state = 1;
            }
            else if (vision_data.age_ms <= VISION_FAILSAFE_TIMEOUT_MS)
            {
                controller_state = 2;
            }
            else
            {
                controller_state = 3;
            }

            if (controller_state != 1)
            {
                filter_initialized = 0;
                velocity_mm_s = 0;
                servo_pulse_us = SERVO_PULSE_CENTER_US;
                servo_center();
            }

            vision_uart_tick(VISION_CONTROL_PERIOD_MS);
            if ((vision_loop_count++ % 25U) == 0U)
            {
                printf("vision: state=%d age=%lu valid=%d x=%d v=%d pulse=%d rx=%lu frames=%lu crc=%lu ovf=%lu\r\n",
                       controller_state, vision_data.age_ms, vision_data.valid,
                       filtered_x_mm, velocity_mm_s, servo_pulse_us,
                       vision_data.received_bytes, vision_data.received_frames,
                       vision_data.crc_errors,
                       vision_data.rx_overflows);
            }
            system_delay_ms(VISION_CONTROL_PERIOD_MS);
        }
    }
#endif

#if LINE_SENSOR_DIAGNOSTIC
    uint8 oled_refresh_tick = 0;

    gray_init();
    system_delay_ms(100);
    if (oled_i2c_init() == OLED_I2C_STATUS_READY)
    {
        printf("oled: ACK on PB2/PB3, address 0x3C\r\n");
    }
    else
    {
        printf("oled: NO ACK on PB2/PB3, address 0x3C\r\n");
    }
    printf("line sensor diagnostic: motors disabled; black line=0\r\n");
    printf("line i2c scan: address=0x%02X (expected 0x12)\r\n",
           gray_i2c_detected_address);
    printf("line error: L1=-35, L4=-5, L5=+5, L8=+35\r\n");

    while (true)
    {
        gray_read();
        gray_get_line_error();
        if (++oled_refresh_tick >= OLED_REFRESH_DIV)
        {
            oled_refresh_tick = 0;
            oled_i2c_show_line_state(gray_raw, gray_line_active_count,
                                     gray_line_error, gray_i2c_status);
        }
        printf("line: i2c=%d ack=0x%X status=0x%02X L1..L8=%d %d %d %d %d %d %d %d active=%d error=%d\r\n",
               gray_i2c_online,
               gray_i2c_ack_mask,
               gray_i2c_status,
               gray_raw[0], gray_raw[1], gray_raw[2], gray_raw[3],
               gray_raw[4], gray_raw[5], gray_raw[6], gray_raw[7],
               gray_line_active_count, gray_line_error);
        system_delay_ms(SPEED_SAMPLE_MS);
    }
#endif

#if LINE_FOLLOW_TEST
    typedef enum
    {
        TASK2_READY = 0,
        TASK2_LEAVING_A,
        TASK2_RUNNING,
        TASK2_FINISHED,
        TASK2_LINE_LOST,
        TASK2_BALANCE_TO_POSITIVE,
        TASK2_BALANCE_TO_NEGATIVE,
        TASK2_BALANCE_FINISHED,
        TASK2_BALANCE_VISION_LOST,
        TASK2_BALANCE_TIMEOUT,
        TASK45_SETTLING_AT_A
    } task2_state_enum;

    int32 line_last_left_count = encoder_left_count;
    int32 line_last_right_count = encoder_right_count;
    task2_state_enum task2_state = TASK2_READY;
    uint32 task2_elapsed_ms = 0;
    uint32 task2_marker_ms = 0;
    uint32 task2_lost_ms = 0;
    uint32 task2_oled_ms = 0;
    uint32 task2_print_ms = TASK2_PRINT_REFRESH_MS;
    uint8 task2_oled_stopped_shown = 0;
    uint8 selected_task = 1;
    int32 task1_start_left_count = 0;
    int32 task1_start_right_count = 0;
    uint32 task1_distance_mm = 0;
    uint8 task1_decelerating = 0;
    uint8 task_lap_marker_seen = 0;
    uint8 oled_i2c_ready;
    vision_uart_data_struct ball_vision_data;
    vision_balance_controller_struct ball_controller = {0};
    uint32 ball_task_elapsed_ms = 0;
    uint32 ball_task_stable_ms = 0;
    int16 ball_task_target_mm = 0;
    uint8 ball_task_vision_valid = 0;
    uint32 ball_drive_vision_lost_ms = 0;
    int32 ball_task_previous_x_mm = 0;
    uint8 ball_task_previous_valid = 0;

    gray_init();
    system_delay_ms(100);
    oled_i2c_ready = oled_i2c_init();
    if (oled_i2c_ready == OLED_I2C_STATUS_READY)
    {
        printf("oled: ready address=0x%02X\r\n", oled_i2c_address());
    }
    else
    {
        printf("oled: offline status=0x%02X\r\n", oled_i2c_ready);
    }
    vision_uart_init();
    servo_init();
    servo_center();
    ball_controller.servo_pulse_us = SERVO_PULSE_CENTER_US;
    oled_i2c_show_task_state(selected_task, TASK2_READY, 0, 0, 0);
    gpio_init(TASK_START_KEY_PIN, GPI, 0, GPI_PULL_UP);
    gpio_init(TASK_SELECT_KEY_PIN, GPI, 0, GPI_PULL_UP);
    pit_ms_init(PIT_TIM_G6, TASK_BUTTON_SCAN_MS, task_button_tick_callback, NULL);
    timer_init(TIM_A1, TIMER_MS);
    timer_start(TIM_A1);
    timer_clear(TIM_A1);
    printf("task menu: PA18 short press selects TASK1..TASK5; PA17 short press starts\r\n");

    while (true)
    {
        int32 line_turn_cps = 0;
        int32 line_left_target = 0;
        int32 line_right_target = 0;
        int32 task1_base_left_pwm = (selected_task == 3) ? TASK3_BASE_LEFT_PWM :
                                   ((selected_task == 4) ? TASK4_BASE_LEFT_PWM :
                                                           TASK2_BASE_LEFT_PWM);
        int32 task1_base_right_pwm = (selected_task == 3) ? TASK3_BASE_RIGHT_PWM :
                                    ((selected_task == 4) ? TASK4_BASE_RIGHT_PWM :
                                                            TASK2_BASE_RIGHT_PWM);
        uint16 line_loop_ms = timer_get(TIM_A1);
        uint8 task2_key_pressed;
        uint8 task_select_pressed;
        uint8 task_start_long_pressed;

        timer_clear(TIM_A1);
        if (line_loop_ms == 0)
        {
            line_loop_ms = 1;
        }

        debug_tick++;
        gray_read();
        gray_get_line_error();
        vision_uart_process();
        vision_uart_get_latest(&ball_vision_data);
        speed_measure_update_period(&line_last_left_count, &line_last_right_count,
                                    line_loop_ms);
        task2_key_pressed = task_button_take_short_press(&task_start_button);
        task_select_pressed = task_button_take_short_press(&task_select_button);
        task_start_long_pressed = task_button_take_long_press(&task_start_button);
        (void)task_button_take_long_press(&task_select_button);

        if ((task2_state == TASK2_READY) && task_select_pressed)
        {
            selected_task++;
            if (selected_task > TASK_COUNT)
            {
                selected_task = 1;
            }
            task2_oled_ms = TASK2_READY_OLED_REFRESH_MS;
            printf("task menu: selected TASK%d\r\n", selected_task);
        }

        if (((task2_state == TASK2_LEAVING_A) || (task2_state == TASK2_RUNNING) ||
             (task2_state == TASK2_BALANCE_TO_POSITIVE) ||
             (task2_state == TASK2_BALANCE_TO_NEGATIVE) ||
             (task2_state == TASK2_BALANCE_FINISHED) ||
             (task2_state == TASK45_SETTLING_AT_A)) &&
            task_start_long_pressed)
        {
            motor_stop();
            control_left_pwm = 0;
            control_right_pwm = 0;
            speed_left_target_cps = 0;
            speed_right_target_cps = 0;
            servo_center();
            ball_controller.servo_pulse_us = SERVO_PULSE_CENTER_US;
            ball_task_target_mm = 0;
            task2_state = (selected_task >= 2) ? TASK2_BALANCE_VISION_LOST : TASK2_LINE_LOST;
            task2_oled_stopped_shown = 0;
            printf("task%d: stopped by PA17 long press\r\n", selected_task);
        }

        if (task2_state == TASK2_READY)
        {
            motor_stop();
            control_left_pwm = 0;
            control_right_pwm = 0;
            speed_left_target_cps = 0;
            speed_right_target_cps = 0;

            if ((selected_task == 1) && task2_key_pressed && gray_i2c_online &&
                (gray_line_active_count > 0))
            {
                task2_state = TASK2_LEAVING_A;
                task2_elapsed_ms = 0;
                task2_marker_ms = 0;
                task2_lost_ms = 0;
                task2_oled_stopped_shown = 0;
                task1_start_left_count = encoder_left_count;
                task1_start_right_count = encoder_right_count;
                task1_distance_mm = 0;
                task1_decelerating = 0;
                task_lap_marker_seen = 0;
                task1_base_left_pwm = TASK2_BASE_LEFT_PWM;
                task1_base_right_pwm = TASK2_BASE_RIGHT_PWM;
                speed_measure_rebase(&line_last_left_count, &line_last_right_count);
                printf("task1: start\r\n");
            }
            else if ((selected_task == 2) && task2_key_pressed)
            {
                if (ball_vision_data.valid &&
                    (ball_vision_data.age_ms <= VISION_POSITION_TIMEOUT_MS) &&
                    (ball_vision_data.x_mm >= -BALL_TASK_START_TOLERANCE_MM) &&
                    (ball_vision_data.x_mm <= BALL_TASK_START_TOLERANCE_MM))
                {
                    task2_state = TASK2_BALANCE_TO_POSITIVE;
                    ball_task_elapsed_ms = 0;
                    ball_task_stable_ms = 0;
                    ball_task_target_mm = BALL_TASK_TARGET_POSITIVE_MM;
                    task2_oled_stopped_shown = 0;
                    vision_balance_reset(&ball_controller);
                    ball_task_previous_x_mm = ball_vision_data.x_mm;
                    ball_task_previous_valid = 1;
                    printf("task2: start, target=+%d mm\r\n", BALL_TASK_TARGET_POSITIVE_MM);
                }
                else
                {
                    printf("task2: start rejected, place ball at O and confirm vision\r\n");
                }
            }
            else if ((selected_task >= 3) && task2_key_pressed)
            {
                int32 start_x_mm = ball_vision_data.x_mm;
                int32 start_limit_mm = (selected_task == 5) ? TASK5_TARGET_LIMIT_MM :
                                                               TASK_DRIVE_CENTER_TOLERANCE_MM;

                if (!gray_i2c_online || (gray_line_active_count == 0))
                {
                    printf("task%d: start rejected, place sensor on black line\r\n", selected_task);
                }
                else if (!ball_vision_data.valid ||
                         (ball_vision_data.age_ms > VISION_POSITION_TIMEOUT_MS))
                {
                    printf("task%d: start rejected, confirm ball vision\r\n", selected_task);
                }
                else if ((start_x_mm < -start_limit_mm) || (start_x_mm > start_limit_mm))
                {
                    printf("task%d: start rejected, x=%d mm outside +/-%d mm\r\n",
                           selected_task, start_x_mm, start_limit_mm);
                }
                else
                {
                    task2_state = TASK2_LEAVING_A;
                    task2_elapsed_ms = 0;
                    task2_marker_ms = 0;
                    task2_lost_ms = 0;
                    task2_oled_stopped_shown = 0;
                    task1_start_left_count = encoder_left_count;
                    task1_start_right_count = encoder_right_count;
                    task1_distance_mm = 0;
                    task1_decelerating = 0;
                    task_lap_marker_seen = 0;
                    ball_drive_vision_lost_ms = 0;
                    task1_base_left_pwm = (selected_task == 3) ? TASK3_BASE_LEFT_PWM :
                                           ((selected_task == 4) ? TASK4_BASE_LEFT_PWM :
                                                                   TASK2_BASE_LEFT_PWM);
                    task1_base_right_pwm = (selected_task == 3) ? TASK3_BASE_RIGHT_PWM :
                                            ((selected_task == 4) ? TASK4_BASE_RIGHT_PWM :
                                                                    TASK2_BASE_RIGHT_PWM);
                    ball_task_target_mm = (selected_task == 5) ? (int16)start_x_mm : 0;
                    ball_task_vision_valid = 1;
                    ball_task_stable_ms = 0;
                    vision_balance_reset(&ball_controller);
                    speed_measure_rebase(&line_last_left_count, &line_last_right_count);
                    printf("task%d: start, ball target=%d mm\r\n",
                           selected_task, ball_task_target_mm);
                }
            }
            else if (task2_key_pressed)
            {
                if (!gray_i2c_online)
                {
                    printf("task1: start rejected, line I2C offline\r\n");
                }
                else
                {
                    printf("task1: start rejected, place sensor on black line\r\n");
                }
            }
        }
        else if (task2_state == TASK45_SETTLING_AT_A)
        {
            motor_stop();
            control_left_pwm = 0;
            control_right_pwm = 0;
            speed_left_target_cps = 0;
            speed_right_target_cps = 0;
            task2_elapsed_ms += line_loop_ms;
            ball_task_vision_valid = vision_balance_update(&ball_controller, &ball_vision_data, 0);

            if (!ball_task_vision_valid)
            {
                ball_task_stable_ms = 0;
            }
            else if (ball_controller.updated_this_call)
            {
                if ((ball_controller.filtered_x_mm >= -TASK_DRIVE_CENTER_TOLERANCE_MM) &&
                    (ball_controller.filtered_x_mm <= TASK_DRIVE_CENTER_TOLERANCE_MM))
                {
                    ball_task_stable_ms += VISION_UART_FRAME_PERIOD_MS;
                    if (ball_task_stable_ms >= TASK4_FINISH_HOLD_MS)
                    {
                        task2_state = TASK2_FINISHED;
                        task2_oled_stopped_shown = 0;
                        servo_center();
                        ball_controller.servo_pulse_us = SERVO_PULSE_CENTER_US;
                        printf("task%d: lap complete time=%u.%02us d=%u x=%d mm\r\n",
                               selected_task, task2_elapsed_ms / 1000,
                               (task2_elapsed_ms % 1000) / 10, task1_distance_mm,
                               ball_controller.filtered_x_mm);
                    }
                }
                else
                {
                    ball_task_stable_ms = 0;
                }
            }
        }
        else if ((task2_state == TASK2_BALANCE_TO_POSITIVE) ||
                 (task2_state == TASK2_BALANCE_TO_NEGATIVE))
        {
            int32 ball_target_error;
            uint8 ball_target_reached = 0;

            motor_stop();
            control_left_pwm = 0;
            control_right_pwm = 0;
            speed_left_target_cps = 0;
            speed_right_target_cps = 0;
            ball_task_vision_valid = vision_balance_update(&ball_controller, &ball_vision_data,
                                                            ball_task_target_mm);

            if (task2_state != TASK2_BALANCE_FINISHED)
            {
                ball_task_elapsed_ms += line_loop_ms;
            }

            if (!ball_task_vision_valid)
            {
                ball_task_stable_ms = 0;
                if ((ball_vision_data.age_ms > VISION_FAILSAFE_TIMEOUT_MS) ||
                    (ball_controller.invalid_duration_ms > VISION_FAILSAFE_TIMEOUT_MS))
                {
                    task2_state = TASK2_BALANCE_VISION_LOST;
                    task2_oled_stopped_shown = 0;
                    ball_task_target_mm = 0;
                    printf("task2: vision lost, servo centered\r\n");
                }
            }
            else if (task2_state != TASK2_BALANCE_FINISHED)
            {
                ball_target_error = ball_controller.filtered_x_mm - ball_task_target_mm;
                if (ball_target_error < 0)
                {
                    ball_target_error = -ball_target_error;
                }

                if (ball_controller.updated_this_call)
                {
                    if (task2_state == TASK2_BALANCE_TO_POSITIVE)
                    {
                        if (ball_target_error <= BALL_TASK_STABLE_TOLERANCE_MM)
                        {
                            ball_target_reached = 1;
                        }
                        else if (ball_task_previous_valid &&
                                 (((ball_task_previous_x_mm < ball_task_target_mm) &&
                                   (ball_controller.filtered_x_mm > ball_task_target_mm)) ||
                                  ((ball_task_previous_x_mm > ball_task_target_mm) &&
                                   (ball_controller.filtered_x_mm < ball_task_target_mm))))
                        {
                            ball_target_reached = 1;
                        }
                    }
                    else if (ball_target_error <= BALL_TASK_STABLE_TOLERANCE_MM)
                    {
                        ball_task_stable_ms += VISION_UART_FRAME_PERIOD_MS;
                        if (ball_task_stable_ms >= BALL_TASK_STABLE_HOLD_MS)
                        {
                            ball_target_reached = 1;
                        }
                    }
                    else
                    {
                        ball_task_stable_ms = 0;
                    }
                    ball_task_previous_x_mm = ball_controller.filtered_x_mm;
                    ball_task_previous_valid = 1;
                }

                if (ball_target_reached)
                {
                    ball_task_stable_ms = 0;
                    if (task2_state == TASK2_BALANCE_TO_POSITIVE)
                    {
                        task2_state = TASK2_BALANCE_TO_NEGATIVE;
                        ball_task_target_mm = BALL_TASK_TARGET_NEGATIVE_MM;
                        printf("task2: reached +%d mm, target=%d mm\r\n",
                               BALL_TASK_TARGET_POSITIVE_MM,
                               BALL_TASK_TARGET_NEGATIVE_MM);
                    }
                    else
                    {
                        task2_state = TASK2_BALANCE_FINISHED;
                        task2_oled_stopped_shown = 0;
                        servo_center();
                        ball_controller.servo_pulse_us = SERVO_PULSE_CENTER_US;
                        printf("task2: complete time=%u.%02us, x=%d mm\r\n",
                               ball_task_elapsed_ms / 1000,
                               (ball_task_elapsed_ms % 1000) / 10,
                               ball_controller.filtered_x_mm);
                    }
                }

                if ((BALL_TASK_MAX_RUNTIME_MS > 0U) &&
                    (task2_state != TASK2_BALANCE_FINISHED) &&
                    (ball_task_elapsed_ms >= BALL_TASK_MAX_RUNTIME_MS))
                {
                    task2_state = TASK2_BALANCE_TIMEOUT;
                    task2_oled_stopped_shown = 0;
                    servo_center();
                    ball_controller.servo_pulse_us = SERVO_PULSE_CENTER_US;
                    ball_task_target_mm = 0;
                    printf("task2: timeout, servo centered\r\n");
                }
            }
        }
        else if ((task2_state == TASK2_LEAVING_A) || (task2_state == TASK2_RUNNING))
        {
            task2_elapsed_ms += line_loop_ms;
            task1_distance_mm = task1_encoder_distance_mm(task1_start_left_count,
                                                           task1_start_right_count);

            if (selected_task >= 3)
            {
                ball_task_vision_valid = vision_balance_update(&ball_controller,
                                                                &ball_vision_data,
                                                                ball_task_target_mm);
                if (ball_task_vision_valid)
                {
                    if (ball_drive_vision_lost_ms > 0)
                    {
                        printf("task%d: vision recovered after %u ms\r\n",
                               selected_task, ball_drive_vision_lost_ms);
                    }
                    ball_drive_vision_lost_ms = 0;
                }
                else
                {
                    ball_drive_vision_lost_ms += line_loop_ms;
                    if ((selected_task >= 4) &&
                        (ball_drive_vision_lost_ms == line_loop_ms))
                    {
                        printf("task%d: vision lost, continuing line for recovery\r\n",
                               selected_task);
                    }
                }

                if (!ball_task_vision_valid && (selected_task < 4) &&
                    ((ball_vision_data.age_ms > VISION_FAILSAFE_TIMEOUT_MS) ||
                     (ball_controller.invalid_duration_ms > VISION_FAILSAFE_TIMEOUT_MS)))
                {
                    motor_stop();
                    control_left_pwm = 0;
                    control_right_pwm = 0;
                    speed_left_target_cps = 0;
                    speed_right_target_cps = 0;
                    servo_center();
                    ball_controller.servo_pulse_us = SERVO_PULSE_CENTER_US;
                    task2_state = TASK2_BALANCE_VISION_LOST;
                    task2_oled_stopped_shown = 0;
                    printf("task%d: vision lost, stopped\r\n", selected_task);
                }
            }

            if ((selected_task == 1) && (task1_distance_mm >= TASK1_DECEL_START_MM))
            {
                uint32 decel_progress_mm = task1_distance_mm - TASK1_DECEL_START_MM;
                uint32 decel_length_mm = TASK1_TRACK_LENGTH_MM - TASK1_DECEL_START_MM;

                task1_decelerating = 1;
                if (decel_progress_mm > decel_length_mm)
                {
                    decel_progress_mm = decel_length_mm;
                }
                task1_base_left_pwm = TASK2_BASE_LEFT_PWM -
                    (TASK2_BASE_LEFT_PWM - TASK1_SLOW_LEFT_PWM) * (int32)decel_progress_mm /
                    (int32)decel_length_mm;
                task1_base_right_pwm = TASK2_BASE_RIGHT_PWM -
                    (TASK2_BASE_RIGHT_PWM - TASK1_SLOW_RIGHT_PWM) * (int32)decel_progress_mm /
                    (int32)decel_length_mm;
            }

            if (((task2_state == TASK2_LEAVING_A) || (task2_state == TASK2_RUNNING)) &&
                (!gray_i2c_online || (gray_line_active_count == 0)))
            {
                task2_lost_ms += line_loop_ms;
            }
            else if ((task2_state == TASK2_LEAVING_A) || (task2_state == TASK2_RUNNING))
            {
                task2_lost_ms = 0;

                if ((task2_state == TASK2_LEAVING_A) &&
                    (gray_line_active_count < TASK2_MARKER_ACTIVE_MIN))
                {
                    task2_state = TASK2_RUNNING;
                    printf("task%d: left A marker\r\n", selected_task);
                }

                if (task2_state == TASK2_RUNNING)
                {
                    if (selected_task == 1)
                    {
                        if (task1_decelerating && (task1_distance_mm >= TASK1_STOP_ARM_MM) &&
                            (gray_line_active_count >= TASK1_STOP_ACTIVE_MIN))
                        {
                            task2_marker_ms += line_loop_ms;
                        }
                        else
                        {
                            task2_marker_ms = 0;
                        }

                        if (task2_marker_ms >= TASK2_MARKER_CONFIRM_MS)
                        {
                            uint32 task1_lap_counts = task1_encoder_average_count(
                                task1_start_left_count, task1_start_right_count);
                            uint32 task1_calibrated_counts_per_meter =
                                task1_lap_counts * 1000 / TASK1_TRACK_LENGTH_MM;

                            motor_stop();
                            control_left_pwm = 0;
                            control_right_pwm = 0;
                            speed_left_target_cps = 0;
                            speed_right_target_cps = 0;
                            task2_state = TASK2_FINISHED;
                            task2_oled_stopped_shown = 0;
                            printf("task1: done time=%u.%02us\r\n",
                                   task2_elapsed_ms / 1000,
                                   (task2_elapsed_ms % 1000) / 10);
                            printf("task1: lap_count=%u, suggested counts/m=%u\r\n",
                                   task1_lap_counts, task1_calibrated_counts_per_meter);
                        }
                    }
                    else if ((selected_task == 3) &&
                             (task1_distance_mm >= TASK3_AB_FINISH_MM))
                    {
                        motor_stop();
                        control_left_pwm = 0;
                        control_right_pwm = 0;
                        speed_left_target_cps = 0;
                        speed_right_target_cps = 0;
                        servo_center();
                        ball_controller.servo_pulse_us = SERVO_PULSE_CENTER_US;
                        task2_state = TASK2_FINISHED;
                        task2_oled_stopped_shown = 0;
                        printf("task3: passed B time=%u.%02us x=%d mm\r\n",
                               task2_elapsed_ms / 1000,
                               (task2_elapsed_ms % 1000) / 10,
                               ball_controller.filtered_x_mm);
                    }
                    else if (selected_task >= 4)
                    {
                        if (!task_lap_marker_seen)
                        {
                            if ((task1_distance_mm >= TASK1_STOP_ARM_MM) &&
                                (gray_line_active_count >= TASK45_MARKER_ACTIVE_MIN))
                            {
                                task2_marker_ms += line_loop_ms;
                            }
                            else
                            {
                                task2_marker_ms = 0;
                            }

                            if (task2_marker_ms >= TASK2_MARKER_CONFIRM_MS)
                            {
                                task_lap_marker_seen = 1;
                                printf("task%d: crossing A marker\r\n", selected_task);
                            }
                        }
                        else if (gray_line_active_count < TASK45_MARKER_ACTIVE_MIN)
                        {
                            motor_stop();
                            control_left_pwm = 0;
                            control_right_pwm = 0;
                            speed_left_target_cps = 0;
                            speed_right_target_cps = 0;
                            if (selected_task == 4)
                            {
                                ball_task_stable_ms = 0;
                                task2_state = TASK45_SETTLING_AT_A;
                                task2_oled_stopped_shown = 0;
                                printf("task4: at A, settling ball x=%d mm\r\n",
                                       ball_controller.filtered_x_mm);
                            }
                            else
                            {
                                servo_center();
                                ball_controller.servo_pulse_us = SERVO_PULSE_CENTER_US;
                                task2_state = TASK2_FINISHED;
                                task2_oled_stopped_shown = 0;
                                printf("task%d: lap complete time=%u.%02us d=%u target=%d x=%d mm\r\n",
                                       selected_task,
                                       task2_elapsed_ms / 1000,
                                       (task2_elapsed_ms % 1000) / 10,
                                       task1_distance_mm,
                                       ball_task_target_mm,
                                       ball_controller.filtered_x_mm);
                            }
                        }
                    }
                }

                if ((task2_state == TASK2_LEAVING_A) || (task2_state == TASK2_RUNNING))
                {
                    if (selected_task == 3)
                    {
                        if (task2_elapsed_ms < TASK3_SOFT_START_MS)
                        {
                            task1_base_left_pwm = TASK3_START_LEFT_PWM +
                                (TASK3_BASE_LEFT_PWM - TASK3_START_LEFT_PWM) *
                                (int32)task2_elapsed_ms / (int32)TASK3_SOFT_START_MS;
                            task1_base_right_pwm = TASK3_START_RIGHT_PWM +
                                (TASK3_BASE_RIGHT_PWM - TASK3_START_RIGHT_PWM) *
                                (int32)task2_elapsed_ms / (int32)TASK3_SOFT_START_MS;
                        }
                        else
                        {
                            task1_base_left_pwm = TASK3_BASE_LEFT_PWM;
                            task1_base_right_pwm = TASK3_BASE_RIGHT_PWM;
                        }
                    }

                    /* Positive error means the line is to the right: speed up left. */
                    line_turn_cps = gray_line_error * TASK2_TURN_PWM_PER_ERROR;
                    line_left_target = task2_pwm_clamp(task1_base_left_pwm + line_turn_cps);
                    line_right_target = task2_pwm_clamp(task1_base_right_pwm - line_turn_cps);
                    control_left_pwm = (int16)line_left_target;
                    control_right_pwm = (int16)line_right_target;
                    speed_left_target_cps = 0;
                    speed_right_target_cps = 0;
                    motor_left_set(control_left_pwm);
                    motor_right_set(control_right_pwm);
                }
            }

            if (((task2_state == TASK2_LEAVING_A) || (task2_state == TASK2_RUNNING)) &&
                (task2_lost_ms >= TASK2_LOST_STOP_MS))
            {
                motor_stop();
                control_left_pwm = 0;
                control_right_pwm = 0;
                speed_left_target_cps = 0;
                speed_right_target_cps = 0;
                task2_state = TASK2_LINE_LOST;
                task2_oled_stopped_shown = 0;
                if (selected_task >= 3)
                {
                    servo_center();
                    ball_controller.servo_pulse_us = SERVO_PULSE_CENTER_US;
                }
                printf("task%d: line lost\r\n", selected_task);
            }

            if (((task2_state == TASK2_LEAVING_A) || (task2_state == TASK2_RUNNING)) &&
                (selected_task == 3) && (task2_elapsed_ms >= TASK3_MAX_RUNTIME_MS))
            {
                motor_stop();
                control_left_pwm = 0;
                control_right_pwm = 0;
                speed_left_target_cps = 0;
                speed_right_target_cps = 0;
                servo_center();
                ball_controller.servo_pulse_us = SERVO_PULSE_CENTER_US;
                task2_state = TASK2_BALANCE_TIMEOUT;
                task2_oled_stopped_shown = 0;
                printf("task%d: timeout, stopped\r\n", selected_task);
            }
        }
        else
        {
            motor_stop();
            control_left_pwm = 0;
            control_right_pwm = 0;
            if (task2_key_pressed)
            {
                if (selected_task >= 2)
                {
                    servo_center();
                    ball_controller.servo_pulse_us = SERVO_PULSE_CENTER_US;
                    ball_task_target_mm = 0;
                }
                task2_state = TASK2_READY;
                task2_oled_ms = TASK2_READY_OLED_REFRESH_MS;
                printf("task%d: ready\r\n", selected_task);
            }
        }

        task2_oled_ms += line_loop_ms;
        if (task2_state == TASK2_READY)
        {
            if (task2_oled_ms >= TASK2_READY_OLED_REFRESH_MS)
            {
                task2_oled_ms = 0;
                oled_i2c_show_task_state(selected_task, (uint8)task2_state, 0,
                                         gray_line_active_count, gray_line_error);
            }
        }
        else if (((task2_state == TASK2_LEAVING_A) || (task2_state == TASK2_RUNNING) ||
                  (task2_state == TASK2_BALANCE_TO_POSITIVE) ||
                  (task2_state == TASK2_BALANCE_TO_NEGATIVE) ||
                  (task2_state == TASK45_SETTLING_AT_A)) &&
                 (task2_oled_ms >= TASK_RUNNING_OLED_REFRESH_MS))
        {
            task2_oled_ms = 0;
            if (selected_task >= 2)
            {
                oled_i2c_show_task_state(selected_task, (uint8)task2_state,
                                          (selected_task == 2) ? ball_task_elapsed_ms :
                                                                 task2_elapsed_ms,
                                          ball_task_vision_valid,
                                          (int16)ball_controller.filtered_x_mm);
            }
            else
            {
                oled_i2c_show_task_state(selected_task, (uint8)task2_state,
                                          task2_elapsed_ms,
                                          gray_line_active_count, gray_line_error);
            }
        }
        else if (((task2_state == TASK2_FINISHED) || (task2_state == TASK2_LINE_LOST) ||
                  (task2_state == TASK2_BALANCE_FINISHED) ||
                  (task2_state == TASK2_BALANCE_VISION_LOST) ||
                  (task2_state == TASK2_BALANCE_TIMEOUT)) &&
                 !task2_oled_stopped_shown)
        {
            uint32 display_elapsed_ms = (selected_task == 2) ? ball_task_elapsed_ms :
                                                               task2_elapsed_ms;

            if (selected_task >= 2)
            {
                oled_i2c_show_task_state(selected_task, (uint8)task2_state,
                                          display_elapsed_ms,
                                          ball_task_vision_valid,
                                          (int16)ball_controller.filtered_x_mm);
            }
            else
            {
                oled_i2c_show_task_state(selected_task, (uint8)task2_state,
                                          display_elapsed_ms,
                                          gray_line_active_count, gray_line_error);
            }
            task2_oled_stopped_shown = 1;
        }
        task2_print_ms += line_loop_ms;
        if (task2_print_ms >= TASK2_PRINT_REFRESH_MS)
        {
            task2_print_ms = 0;
            if (selected_task == 2)
            {
                printf("task2: state=%d target=%d x=%d valid=%d pulse=%d t=%u.%02u stable=%u\r\n",
                       task2_state, ball_task_target_mm, ball_controller.filtered_x_mm,
                       ball_task_vision_valid,
                       ball_controller.servo_pulse_us,
                       ball_task_elapsed_ms / 1000,
                       (ball_task_elapsed_ms % 1000) / 10,
                       ball_task_stable_ms);
            }
            else if (selected_task >= 3)
            {
                printf("task%d: state=%d t=%u.%02u d=%u E=%d target=%d x=%d valid=%d pulse=%d\r\n",
                       selected_task, task2_state,
                       task2_elapsed_ms / 1000,
                       (task2_elapsed_ms % 1000) / 10,
                       task1_distance_mm, gray_line_error,
                       ball_task_target_mm, ball_controller.filtered_x_mm,
                       ball_task_vision_valid, ball_controller.servo_pulse_us);
            }
            else
            {
                printf("task%d: state=%d i2c=%d t=%u.%02u d=%u E=%d V=%d/%d\r\n",
                       selected_task, task2_state, gray_i2c_online,
                       task2_elapsed_ms / 1000,
                       (task2_elapsed_ms % 1000) / 10,
                       task1_distance_mm, gray_line_error,
                       speed_left_cps, speed_right_cps);
            }
        }
        vision_uart_tick(line_loop_ms);
        system_delay_ms(LINE_LOOP_DELAY_MS);
    }
#endif

#if RIGHT_ENCODER_ISOLATION_TEST
    int32 right_last_count = encoder_right_count;

    printf("right encoder isolation: motor output is disabled\r\n");
    printf("turn ONLY the right wheel forward by hand\r\n");

    while (true)
    {
        int32 right_current_count = encoder_right_count;
        int32 right_delta = right_current_count - right_last_count;

        right_last_count = right_current_count;
        printf("right encoder: count=%d d=%d A=%d B=%d\r\n",
               right_current_count, right_delta,
               gpio_get_level(B19), gpio_get_level(B20));
        system_delay_ms(SPEED_SAMPLE_MS);
    }
#endif

#if ENCODER_PWM_DIAGNOSTIC
    int32 left_last_count = encoder_left_count;
    int32 right_last_count = encoder_right_count;
    uint32 encoder_diag_tick = 0;

    printf("encoder PWM test: lift wheels\r\n");
    printf("wait -> right forward -> stop -> left forward -> stop\r\n");

    while (true)
    {
        int32 left_current_count = encoder_left_count;
        int32 right_current_count = encoder_right_count;
        int32 left_delta = left_current_count - left_last_count;
        int32 right_delta = right_current_count - right_last_count;

        left_last_count = left_current_count;
        right_last_count = right_current_count;
        if (encoder_diag_tick == 20)
        {
            motor_right_set(5240);
            printf("encoder PWM test: RIGHT running\r\n");
        }
        if (encoder_diag_tick == 70)
        {
            motor_stop();
            printf("encoder PWM test: RIGHT stopped\r\n");
        }
        if (encoder_diag_tick == 80)
        {
            motor_left_set(5240);
            printf("encoder PWM test: LEFT running\r\n");
        }
        if (encoder_diag_tick == 130)
        {
            motor_stop();
            printf("encoder PWM test: LEFT stopped\r\n");
        }

        printf("encoder pwm diag: tick=%d L=%d A=%d B=%d R=%d A=%d B=%d\r\n",
               encoder_diag_tick, left_delta,
               gpio_get_level(A22), gpio_get_level(A21),
               right_delta, gpio_get_level(B19), gpio_get_level(B20));
        encoder_diag_tick++;
        system_delay_ms(SPEED_SAMPLE_MS);
    }
#endif

#if PWM_SCAN_DIAGNOSTIC
    int32 scan_last_left_count = 0;
    int32 scan_last_right_count = 0;
    uint32 scan_step = 0;
    uint32 scan_tick = 0;
    static const uint16 scan_pwm_table[] = {0, 2000, 4000, 6000, 8000};
    const uint32 scan_level_count = sizeof(scan_pwm_table) / sizeof(scan_pwm_table[0]);

    printf("PWM scan: lift wheels; each level lasts 8 s\r\n");
    printf("PWM scan: LEFT 0/2000/4000/6000/8000, then RIGHT\r\n");

    while (true)
    {
        uint16 scan_pwm;
        uint32 scan_motor;

        speed_measure_update(&scan_last_left_count, &scan_last_right_count);
        scan_motor = scan_step / scan_level_count;
        scan_pwm = scan_pwm_table[scan_step % scan_level_count];

        if (scan_motor == 0)
        {
            motor_stop();
            motor_left_set(scan_pwm);
            control_left_pwm = scan_pwm;
            control_right_pwm = 0;
        }
        else if (scan_motor == 1)
        {
            motor_stop();
            motor_right_set(scan_pwm);
            control_left_pwm = 0;
            control_right_pwm = scan_pwm;
        }
        else
        {
            motor_stop();
            control_left_pwm = 0;
            control_right_pwm = 0;
        }

        printf("pwm scan: %s pwm=%d tick=%d Lraw=%d L=%d Rraw=%d R=%d\r\n",
               (scan_motor == 0) ? "LEFT" : ((scan_motor == 1) ? "RIGHT" : "DONE"),
               scan_pwm, scan_tick, speed_left_raw_delta, speed_left_cps,
               speed_right_raw_delta, speed_right_cps);

        if (++scan_tick >= PWM_SCAN_LEVEL_TICKS)
        {
            scan_tick = 0;
            scan_step++;
            if (scan_step >= (scan_level_count * 2))
            {
                motor_stop();
                printf("pwm scan: complete\r\n");
                while (true)
                {
                    system_delay_ms(1000);
                }
            }
        }

        system_delay_ms(SPEED_SAMPLE_MS);
    }
#endif

    int32 last_left_count = 0;
    int32 last_right_count = 0;

    printf("encoder speed test: lift wheels\r\n");
    printf("speed test: wait -> forward open loop -> stop\r\n");

    while (true)
    {
        debug_tick++;
        debug_value = 1234;
        speed_measure_update(&last_left_count, &last_right_count);

        if (motor_test_phase == 0)
        {
            motor_stop();
            control_left_pwm = 0;
            control_right_pwm = 0;

            if (++motor_test_tick >= OPEN_LOOP_WAIT_TICKS)
            {
                motor_test_armed = 1;
                motor_test_phase = 1;
                motor_test_tick = 0;
                open_loop_left_sum = 0;
                open_loop_right_sum = 0;
                open_loop_samples = 0;
                motor_left_set(OPEN_LOOP_PWM);
                motor_right_set(OPEN_LOOP_PWM);
            }
        }
        else if (motor_test_phase == 1)
        {
            /* Ignore the first second while the motor and speed filter settle. */
            if (motor_test_tick >= OPEN_LOOP_SETTLE_TICKS)
            {
                open_loop_left_sum += speed_left_cps;
                open_loop_right_sum += speed_right_cps;
                open_loop_samples++;
            }
            control_left_pwm = OPEN_LOOP_PWM;
            control_right_pwm = OPEN_LOOP_PWM;
            if (++motor_test_tick >= OPEN_LOOP_RUN_TICKS)
            {
                motor_stop();
                control_left_pwm = 0;
                control_right_pwm = 0;
                speed_target_cps = (open_loop_left_sum / (int32)open_loop_samples
                                  + open_loop_right_sum / (int32)open_loop_samples) / 2;
                if (speed_target_cps < 0)
                {
                    speed_target_cps = -speed_target_cps;
                }
                motor_test_phase = 2;
                motor_test_tick = 0;
                printf("speed target calibrated: %d counts/s\r\n", speed_target_cps);
            }
        }
        else if (motor_test_phase == 2)
        {
            motor_stop();
            control_left_pwm = 0;
            control_right_pwm = 0;
            speed_measure_rebase(&last_left_count, &last_right_count);
            if (++motor_test_tick >= CLOSED_LOOP_WAIT_TICKS)
            {
                motor_test_phase = 3;
                motor_test_tick = 0;
                closed_loop_warmup_tick = 0;
                speed_measure_rebase(&last_left_count, &last_right_count);
                control_left_pwm = OPEN_LOOP_PWM;
                control_right_pwm = OPEN_LOOP_PWM;
                motor_left_set(OPEN_LOOP_PWM);
                motor_right_set(OPEN_LOOP_PWM);
                printf("speed P test: target=%d counts/s\r\n", speed_target_cps);
            }
        }
        else if (motor_test_phase == 3)
        {
            if (closed_loop_warmup_tick++ >= CLOSED_LOOP_WARMUP_TICKS)
            {
                speed_closed_loop_update();
            }
            if (++motor_test_tick >= CLOSED_LOOP_RUN_TICKS)
            {
                motor_stop();
                control_left_pwm = 0;
                control_right_pwm = 0;
                motor_test_phase = 4;
                printf("speed P test: complete\r\n");
            }
        }
        else
        {
            motor_stop();
            control_left_pwm = 0;
            control_right_pwm = 0;
        }

        speed_test_print();
        system_delay_ms(SPEED_SAMPLE_MS);
    }
}
