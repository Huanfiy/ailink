/*
 * bridge_pwm.c - Host-controlled hardware PWM on the USB GPIO bank.
 *
 * All eight bank pins have a TIM channel on the F446 LQFP64:
 *
 *   bit  pin   timer        shared period
 *   0    PB0   pwm3  CH3    with bit 1
 *   1    PB1   pwm3  CH4    with bit 0
 *   2    PB2   pwm2  CH4    with bit 5
 *   3    PB8   pwm10 CH1    independent
 *   4    PB9   pwm11 CH1    independent
 *   5    PB10  pwm2  CH3    with bit 2
 *   6    PA1   pwm5  CH2    independent
 *   7    PA8   pwm1  CH1    independent
 *
 * Requests 0x65/0x66 (after OTA 0x63/0x64). SET takes an 8-byte little-endian
 * payload {period_ns, pulse_ns}; enable=0 may omit the payload. GET returns
 * 12 bytes {period_ns, pulse_ns, flags} with flags bit0 = enabled.
 *
 * Pin mux is deferred to board_pwm_pin_attach() so boot does not steal the
 * pins from GPIO. Handler runs in USB ISR: rt_pwm_* is register-level after
 * the devices have been initialised.
 *
 * SPDX-License-Identifier: Apache-2.0
 */
#include <rtdevice.h>
#include <board.h>
#include <drv_gpio.h>

#include "usbd_core.h"

#include "usb_bridge.h"

#ifdef BSP_USING_PWM

#define PWM_PIN_COUNT 8U
#define PWM_SET_PAYLOAD_LEN 8U
#define PWM_GET_REPLY_LEN 12U
#define PWM_PERIOD_NS_MIN 1000U       /* 1 us -> 1 MHz ceiling */
#define PWM_PERIOD_NS_MAX 1000000000U /* 1 s -> 1 Hz floor */

struct pwm_pin
{
    const char *dev_name;
    uint8_t channel; /* 1-based RT-Thread PWM channel */
    uint8_t timer_id;
    rt_base_t pin;
};

/* timer_id groups pins that share ARR/PSC (same frequency). */
static const struct pwm_pin pwm_pin_map[PWM_PIN_COUNT] = {
    {"pwm3", 3, 3, GET_PIN(B, 0)},
    {"pwm3", 4, 3, GET_PIN(B, 1)},
    {"pwm2", 4, 2, GET_PIN(B, 2)},
    {"pwm10", 1, 10, GET_PIN(B, 8)},
    {"pwm11", 1, 11, GET_PIN(B, 9)},
    {"pwm2", 3, 2, GET_PIN(B, 10)},
    {"pwm5", 2, 5, GET_PIN(A, 1)},
    {"pwm1", 1, 1, GET_PIN(A, 8)},
};

struct pwm_pin_state
{
    struct rt_device_pwm *dev;
    uint32_t period_ns;
    uint32_t pulse_ns;
    uint8_t enabled;
};

static struct pwm_pin_state pwm_state[PWM_PIN_COUNT];
static uint8_t pwm_active_mask;

static void pwm_stop_bit(uint8_t bit)
{
    struct pwm_pin_state *st;

    if (bit >= PWM_PIN_COUNT)
    {
        return;
    }
    st = &pwm_state[bit];
    if ((st->enabled == 0U) || (st->dev == RT_NULL))
    {
        return;
    }
    (void)rt_pwm_disable(st->dev, pwm_pin_map[bit].channel);
    st->enabled = 0;
    pwm_active_mask &= (uint8_t)~(1U << bit);
}

static rt_err_t pwm_apply_bit(uint8_t bit, uint32_t period_ns, uint32_t pulse_ns)
{
    struct pwm_pin_state *st = &pwm_state[bit];

    if (st->dev == RT_NULL)
    {
        return -RT_ERROR;
    }
    if (board_pwm_pin_attach(bit) != 0)
    {
        return -RT_ERROR;
    }
    if (rt_pwm_set(st->dev, pwm_pin_map[bit].channel, period_ns, pulse_ns) != RT_EOK)
    {
        return -RT_ERROR;
    }
    st->period_ns = period_ns;
    st->pulse_ns = pulse_ns;
    if (st->enabled == 0U)
    {
        if (rt_pwm_enable(st->dev, pwm_pin_map[bit].channel) != RT_EOK)
        {
            return -RT_ERROR;
        }
        st->enabled = 1;
        pwm_active_mask |= (1U << bit);
        bridge_gpio_clear_output_mask((uint8_t)(1U << bit));
    }
    return RT_EOK;
}

static void pwm_sync_siblings(uint8_t bit, uint32_t period_ns)
{
    uint8_t i;
    uint8_t timer_id = pwm_pin_map[bit].timer_id;

    for (i = 0; i < PWM_PIN_COUNT; i++)
    {
        if ((i == bit) || (pwm_pin_map[i].timer_id != timer_id) || (pwm_state[i].enabled == 0U))
        {
            continue;
        }
        pwm_state[i].period_ns = period_ns;
        (void)rt_pwm_set(pwm_state[i].dev, pwm_pin_map[i].channel, period_ns, pwm_state[i].pulse_ns);
    }
}

uint8_t bridge_pwm_active_mask(void)
{
    return pwm_active_mask;
}

void bridge_pwm_release_mask(uint8_t mask)
{
    uint8_t i;

    for (i = 0; i < PWM_PIN_COUNT; i++)
    {
        if (mask & (1U << i))
        {
            pwm_stop_bit(i);
        }
    }
}

int bridge_pwm_request_handler(struct usb_setup_packet *setup, uint8_t **data, uint32_t *len)
{
    uint8_t pin;

    switch (setup->bRequest)
    {
    case USB_BRIDGE_PWM_REQ_SET: {
        uint8_t enable = (uint8_t)((setup->wValue >> 8) & 0xFF);
        uint32_t period_ns;
        uint32_t pulse_ns;

        pin = (uint8_t)(setup->wValue & 0xFF);
        if ((pin >= PWM_PIN_COUNT) || (enable > 1U))
        {
            return -1;
        }
        if (enable == 0U)
        {
            pwm_stop_bit(pin);
            rt_pin_mode(pwm_pin_map[pin].pin, PIN_MODE_INPUT);
            return 0;
        }
        if (setup->wLength < PWM_SET_PAYLOAD_LEN)
        {
            return -1;
        }
        rt_memcpy(&period_ns, *data, sizeof(period_ns));
        rt_memcpy(&pulse_ns, *data + 4, sizeof(pulse_ns));
        if ((period_ns < PWM_PERIOD_NS_MIN) || (period_ns > PWM_PERIOD_NS_MAX) || (pulse_ns > period_ns))
        {
            return -1;
        }
        if (pwm_apply_bit(pin, period_ns, pulse_ns) != RT_EOK)
        {
            return -1;
        }
        pwm_sync_siblings(pin, period_ns);
        return 0;
    }

    case USB_BRIDGE_PWM_REQ_GET: {
        uint32_t flags;

        pin = (uint8_t)(setup->wValue & 0xFF);
        if (pin >= PWM_PIN_COUNT)
        {
            return -1;
        }
        flags = pwm_state[pin].enabled ? 1U : 0U;
        rt_memcpy(*data, &pwm_state[pin].period_ns, sizeof(uint32_t));
        rt_memcpy(*data + 4, &pwm_state[pin].pulse_ns, sizeof(uint32_t));
        rt_memcpy(*data + 8, &flags, sizeof(flags));
        *len = (setup->wLength < PWM_GET_REPLY_LEN) ? setup->wLength : PWM_GET_REPLY_LEN;
        return 0;
    }

    default:
        return -1;
    }
}

static int bridge_pwm_init(void)
{
    uint8_t i;

    for (i = 0; i < PWM_PIN_COUNT; i++)
    {
        pwm_state[i].dev = (struct rt_device_pwm *)rt_device_find(pwm_pin_map[i].dev_name);
        if (pwm_state[i].dev == RT_NULL)
        {
            rt_kprintf("[pwm] %s not found, bank bit %u disabled\n", pwm_pin_map[i].dev_name, i);
        }
    }
    return RT_EOK;
}
INIT_COMPONENT_EXPORT(bridge_pwm_init);

#else /* !BSP_USING_PWM */

uint8_t bridge_pwm_active_mask(void)
{
    return 0;
}

void bridge_pwm_release_mask(uint8_t mask)
{
    (void)mask;
}

int bridge_pwm_request_handler(struct usb_setup_packet *setup, uint8_t **data, uint32_t *len)
{
    (void)setup;
    (void)data;
    (void)len;
    return -1;
}

#endif /* BSP_USING_PWM */
