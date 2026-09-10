/*
 * pwm_pin.c - On-demand TIM AF mux for the USB GPIO-bank PWM pins.
 *
 * drv_pwm calls HAL_TIM_MspPostInit at device init; that hook stays empty
 * so the eight bank pins remain GPIO until the host starts PWM.
 *
 * SPDX-License-Identifier: Apache-2.0
 */
#include <rtthread.h>
#include <board.h>
#include <drv_common.h>

#ifdef BSP_USING_PWM

#define PWM_BANK_BITS 8U

struct pwm_af_pin
{
    GPIO_TypeDef *port;
    uint16_t pin;
    uint8_t af;
};

/* bit 0..7 = PB0, PB1, PB2, PB8, PB9, PB10, PA1, PA8 */
static const struct pwm_af_pin pwm_af_map[PWM_BANK_BITS] = {
    {GPIOB, GPIO_PIN_0, GPIO_AF2_TIM3},   /* TIM3_CH3  */
    {GPIOB, GPIO_PIN_1, GPIO_AF2_TIM3},   /* TIM3_CH4  */
    {GPIOB, GPIO_PIN_2, GPIO_AF1_TIM2},   /* TIM2_CH4  */
    {GPIOB, GPIO_PIN_8, GPIO_AF3_TIM10},  /* TIM10_CH1 */
    {GPIOB, GPIO_PIN_9, GPIO_AF3_TIM11},  /* TIM11_CH1 */
    {GPIOB, GPIO_PIN_10, GPIO_AF1_TIM2},  /* TIM2_CH3  */
    {GPIOA, GPIO_PIN_1, GPIO_AF2_TIM5},   /* TIM5_CH2  */
    {GPIOA, GPIO_PIN_8, GPIO_AF1_TIM1},   /* TIM1_CH1  */
};

void HAL_TIM_MspPostInit(TIM_HandleTypeDef *htim)
{
    (void)htim;
}

int board_pwm_pin_attach(uint8_t bank_bit)
{
    GPIO_InitTypeDef gpio = {0};
    const struct pwm_af_pin *map;

    if (bank_bit >= PWM_BANK_BITS)
    {
        return -1;
    }

    map = &pwm_af_map[bank_bit];
    if (map->port == GPIOA)
    {
        __HAL_RCC_GPIOA_CLK_ENABLE();
    }
    else
    {
        __HAL_RCC_GPIOB_CLK_ENABLE();
    }

    gpio.Pin = map->pin;
    gpio.Mode = GPIO_MODE_AF_PP;
    gpio.Pull = GPIO_NOPULL;
    gpio.Speed = GPIO_SPEED_FREQ_VERY_HIGH;
    gpio.Alternate = map->af;
    HAL_GPIO_Init(map->port, &gpio);
    return 0;
}

#endif /* BSP_USING_PWM */
