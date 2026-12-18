#include "bsp_encoder.h"

/* New expansion board: left A=PA22/B=PA21; right A=PB19/B=PB20. */
#define ENCODER_LEFT_A       (A22)
#define ENCODER_LEFT_B       (A21)
#define ENCODER_RIGHT_A      (B19)
#define ENCODER_RIGHT_B      (B20)

/* Change only these two signs after the forward-direction test if needed. */
#define ENCODER_LEFT_SIGN    (-1)
#define ENCODER_RIGHT_SIGN   (1)

volatile int32 encoder_left_count = 0;
volatile int32 encoder_right_count = 0;
volatile uint8 encoder_left_a_level = 0;
volatile uint8 encoder_left_b_level = 0;
volatile uint8 encoder_right_a_level = 0;
volatile uint8 encoder_right_b_level = 0;

static uint8 encoder_left_state = 0;
static uint8 encoder_right_state = 0;
static int32 encoder_left_last_print = 0;
static int32 encoder_right_last_print = 0;

/* Index: previous AB state in the high two bits, current state in the low two. */
static const int8 encoder_transition_table[16] =
{
     0,  1, -1,  0,
    -1,  0,  0,  1,
     1,  0,  0, -1,
     0, -1,  1,  0
};

static uint8 encoder_read_state (gpio_pin_enum a_pin, gpio_pin_enum b_pin)
{
    return (uint8)((gpio_get_level(a_pin) << 1) | gpio_get_level(b_pin));
}

static void encoder_edge_callback (uint32 state, void *ptr)
{
    uint8 left_new_state;
    uint8 right_new_state;

    (void)state;
    (void)ptr;

    left_new_state = encoder_read_state(ENCODER_LEFT_A, ENCODER_LEFT_B);
    right_new_state = encoder_read_state(ENCODER_RIGHT_A, ENCODER_RIGHT_B);

    encoder_left_count += ENCODER_LEFT_SIGN * encoder_transition_table[(encoder_left_state << 2) | left_new_state];
    encoder_right_count += ENCODER_RIGHT_SIGN * encoder_transition_table[(encoder_right_state << 2) | right_new_state];

    encoder_left_state = left_new_state;
    encoder_right_state = right_new_state;
}

void encoder_init(void)
{
    gpio_init(ENCODER_LEFT_A, GPI, 0, GPI_PULL_UP);
    gpio_init(ENCODER_LEFT_B, GPI, 0, GPI_PULL_UP);
    gpio_init(ENCODER_RIGHT_A, GPI, 0, GPI_PULL_UP);
    gpio_init(ENCODER_RIGHT_B, GPI, 0, GPI_PULL_UP);

    encoder_left_count = 0;
    encoder_right_count = 0;
    encoder_left_state = encoder_read_state(ENCODER_LEFT_A, ENCODER_LEFT_B);
    encoder_right_state = encoder_read_state(ENCODER_RIGHT_A, ENCODER_RIGHT_B);

    /* Capture every AB edge; 1 ms polling aliases at normal motor speed. */
    exti_init(ENCODER_LEFT_A, EXTI_TRIGGER_BOTH, encoder_edge_callback, NULL);
    exti_init(ENCODER_LEFT_B, EXTI_TRIGGER_BOTH, encoder_edge_callback, NULL);
    exti_init(ENCODER_RIGHT_A, EXTI_TRIGGER_BOTH, encoder_edge_callback, NULL);
    exti_init(ENCODER_RIGHT_B, EXTI_TRIGGER_BOTH, encoder_edge_callback, NULL);
}

void encoder_update(void)
{
    encoder_edge_callback(0, NULL);
}

void encoder_sample_and_print(void)
{
    int32 left_delta;
    int32 right_delta;

    encoder_left_a_level = gpio_get_level(ENCODER_LEFT_A);
    encoder_left_b_level = gpio_get_level(ENCODER_LEFT_B);
    encoder_right_a_level = gpio_get_level(ENCODER_RIGHT_A);
    encoder_right_b_level = gpio_get_level(ENCODER_RIGHT_B);
    left_delta = encoder_left_count - encoder_left_last_print;
    right_delta = encoder_right_count - encoder_right_last_print;
    encoder_left_last_print = encoder_left_count;
    encoder_right_last_print = encoder_right_count;

    printf("encoder: L=%d d=%d/%d,%d R=%d d=%d/%d,%d\r\n",
           encoder_left_count, left_delta,
           encoder_left_a_level, encoder_left_b_level,
           encoder_right_count, right_delta,
           encoder_right_a_level, encoder_right_b_level);
}
