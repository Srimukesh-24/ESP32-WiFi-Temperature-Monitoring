
#include <stdio.h>
#include <stdint.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "esp_wifi.h"
#include "esp_event.h"
#include "esp_log.h"
#include "nvs_flash.h"
#include "esp_netif.h"
#include "esp_err.h"
#include "driver/gpio.h"
#include "esp_rom_sys.h"

#define DHT_PIN GPIO_NUM_25

static void wifi_event(void *arg, esp_event_base_t base,
                       int32_t id, void *data)
{
    if (base == WIFI_EVENT && id == WIFI_EVENT_STA_START)
        esp_wifi_connect();

    if (base == WIFI_EVENT && id == WIFI_EVENT_STA_DISCONNECTED) {
        printf("WiFi reconnecting...\n");
        esp_wifi_connect();
    }

    if (base == IP_EVENT && id == IP_EVENT_STA_GOT_IP)
        printf("WiFi Connected!\n");
}

static int wait_level(int level, int timeout)
{
    while (gpio_get_level(DHT_PIN) != level && timeout > 0) {
        esp_rom_delay_us(1);
        timeout--;
    }
    return timeout;
}

static int read_dht22(float *temperature, float *humidity)
{
    uint8_t data[5] = {0};

    gpio_set_direction(DHT_PIN, GPIO_MODE_OUTPUT);
    gpio_set_level(DHT_PIN, 0);
    esp_rom_delay_us(1200);

    gpio_set_level(DHT_PIN, 1);
    esp_rom_delay_us(30);

    gpio_set_direction(DHT_PIN, GPIO_MODE_INPUT);

    if (!wait_level(0, 100)) return -1;
    if (!wait_level(1, 100)) return -1;
    if (!wait_level(0, 100)) return -1;

    for (int i = 0; i < 40; i++) {
        if (!wait_level(1, 100)) return -1;

        esp_rom_delay_us(40);

        if (gpio_get_level(DHT_PIN)) {
            data[i / 8] |= (1 << (7 - (i % 8)));
        }

        if (!wait_level(0, 100)) return -1;
    }

    if (data[4] != (uint8_t)(data[0] + data[1] + data[2] + data[3]))
        return -1;

    *humidity = ((data[0] << 8) | data[1]) / 10.0;

    int raw_temp = ((data[2] & 0x7F) << 8) | data[3];
    *temperature = raw_temp / 10.0;

    if (data[2] & 0x80) *temperature = -*temperature;

    return 0;
}

void app_main(void)
{
    ESP_ERROR_CHECK(nvs_flash_init());
    ESP_ERROR_CHECK(esp_netif_init());
    ESP_ERROR_CHECK(esp_event_loop_create_default());
    esp_netif_create_default_wifi_sta();

    wifi_init_config_t cfg = WIFI_INIT_CONFIG_DEFAULT();
    ESP_ERROR_CHECK(esp_wifi_init(&cfg));

    ESP_ERROR_CHECK(esp_event_handler_register(
        WIFI_EVENT, ESP_EVENT_ANY_ID, wifi_event, NULL));
    ESP_ERROR_CHECK(esp_event_handler_register(
        IP_EVENT, IP_EVENT_STA_GOT_IP, wifi_event, NULL));

    wifi_config_t wifi_config = {
        .sta = {
            .ssid = "Wokwi-GUEST",
            .password = "",
        },
    };

    ESP_ERROR_CHECK(esp_wifi_set_mode(WIFI_MODE_STA));
    ESP_ERROR_CHECK(esp_wifi_set_config(WIFI_IF_STA, &wifi_config));
    ESP_ERROR_CHECK(esp_wifi_start());

    printf("Temperature Monitoring Device Running\n");

    while (1) {
        float temperature, humidity;

        if (read_dht22(&temperature, &humidity) == 0) {
            printf("Temperature: %.1f C | Humidity: %.1f %%\n",
                   temperature, humidity);
        } else {
            printf("DHT22 reading failed. Retrying...\n");
        }

        vTaskDelay(pdMS_TO_TICKS(2500));
    }
}
