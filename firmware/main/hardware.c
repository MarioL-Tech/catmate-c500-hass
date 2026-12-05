#include <stdatomic.h>

#include "driver/gpio.h"
#include "driver/ledc.h"
#include "esp_check.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "hardware.h"

extern void catmate_motor_run(void);

enum {
    motor_pin = GPIO_NUM_10,
    buzzer_pin = GPIO_NUM_11,
    position_pin = GPIO_NUM_12,
    buzzer_hz = 440,
    buzzer_duty = 512,
};

static const char *TAG = "catmate_hw";
static TaskHandle_t motor_worker;
static atomic_bool motor_busy;
static bool buzzer_on;

bool catmate_hw_aligned(void)
{
    return gpio_get_level(position_pin) != CATMATE_POSITION_ACTIVE_LOW;
}

void catmate_hw_motor(bool on)
{
    ESP_ERROR_CHECK(gpio_set_level(motor_pin, on));
}

bool catmate_hw_buzzer(bool on)
{
    if (ledc_set_duty(LEDC_LOW_SPEED_MODE, LEDC_CHANNEL_0, on ? buzzer_duty : 0) != ESP_OK ||
        ledc_update_duty(LEDC_LOW_SPEED_MODE, LEDC_CHANNEL_0) != ESP_OK) return false;
    buzzer_on = on;
    ESP_LOGI(TAG, "Buzzer %s", on ? "on (440 Hz)" : "off");
    return true;
}

bool catmate_hw_idle(void)
{
    return !atomic_load(&motor_busy) && !buzzer_on;
}

uint64_t catmate_hw_now_ms(void)
{
    return esp_timer_get_time() / 1000;
}

void catmate_hw_wait_tick(void)
{
    vTaskDelay(1);
}

static void motor_task(void *arg)
{
    bool last_aligned = catmate_hw_aligned();
    for (;;) {
        if (ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(50))) {
            catmate_motor_run();
            atomic_store(&motor_busy, false);
        }
        bool aligned = catmate_hw_aligned();
        if (aligned != last_aligned) {
            ESP_LOGI(TAG, "Position GPIO12 level=%d aligned=%d", gpio_get_level(position_pin), aligned);
            last_aligned = aligned;
        }
    }
}

bool catmate_hw_request_turn(void)
{
    bool expected = false;
    if (!atomic_compare_exchange_strong(&motor_busy, &expected, true)) return false;
    xTaskNotifyGive(motor_worker);
    return true;
}

void catmate_hw_init(void)
{
    // Preload the inactive low level before enabling the outputs.
    ESP_ERROR_CHECK(gpio_set_level(motor_pin, 0));
    ESP_ERROR_CHECK(gpio_set_level(buzzer_pin, 0));
    const gpio_config_t outputs = {
        .pin_bit_mask = (1ULL << motor_pin) | (1ULL << buzzer_pin),
        .mode = GPIO_MODE_OUTPUT,
        .pull_down_en = GPIO_PULLDOWN_ENABLE,
    };
    ESP_ERROR_CHECK(gpio_config(&outputs));
    const ledc_timer_config_t buzzer_timer = {
        .speed_mode = LEDC_LOW_SPEED_MODE,
        .duty_resolution = LEDC_TIMER_10_BIT,
        .timer_num = LEDC_TIMER_0,
        .freq_hz = buzzer_hz,
        .clk_cfg = LEDC_AUTO_CLK,
    };
    ESP_ERROR_CHECK(ledc_timer_config(&buzzer_timer));
    const ledc_channel_config_t buzzer_channel = {
        .gpio_num = buzzer_pin,
        .speed_mode = LEDC_LOW_SPEED_MODE,
        .channel = LEDC_CHANNEL_0,
        .timer_sel = LEDC_TIMER_0,
        .duty = 0,
        .hpoint = 0,
    };
    ESP_ERROR_CHECK(ledc_channel_config(&buzzer_channel));
    const gpio_config_t input = {
        .pin_bit_mask = 1ULL << position_pin,
        .mode = GPIO_MODE_INPUT,
        .pull_up_en = CATMATE_POSITION_ACTIVE_LOW ? GPIO_PULLUP_ENABLE : GPIO_PULLUP_DISABLE,
        .pull_down_en = CATMATE_POSITION_ACTIVE_LOW ? GPIO_PULLDOWN_DISABLE : GPIO_PULLDOWN_ENABLE,
    };
    ESP_ERROR_CHECK(gpio_config(&input));
    ESP_LOGI(TAG, "Motor GPIO10 and buzzer GPIO11 low (off); position GPIO12 level=%d active=%d",
             gpio_get_level(position_pin), !CATMATE_POSITION_ACTIVE_LOW);
    ESP_ERROR_CHECK(xTaskCreate(motor_task, "motor", 3072, NULL, 6, &motor_worker) == pdPASS ? ESP_OK : ESP_ERR_NO_MEM);
}
