
#include <stdio.h>
#include <stdint.h>
#include <stdbool.h>
#include <string.h>
#include <stdlib.h>
#include <errno.h>

#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#include "esp_wifi.h"
#include "esp_event.h"
#include "esp_netif.h"
#include "esp_err.h"
#include "nvs_flash.h"
#include "esp_rom_sys.h"

#include "driver/gpio.h"

#include "lwip/sockets.h"
#include "lwip/netdb.h"

#define DHT_PIN GPIO_NUM_25

#define MQTT_HOST "broker.emqx.io"
#define MQTT_PORT "1883"
#define MQTT_TOPIC "srimukesh/esp32/dht22"

#define BUFFER_SIZE 20

static volatile bool wifi_connected = false;
static int mqtt_socket = -1;

typedef struct {
    float temperature;
    float humidity;
} SensorData;

static SensorData offline_buffer[BUFFER_SIZE];
static int buffer_count = 0;

/* WiFi events */
static void wifi_event(void *arg,
                       esp_event_base_t base,
                       int32_t id,
                       void *data)
{
    if (base == WIFI_EVENT &&
        id == WIFI_EVENT_STA_START) {
        esp_wifi_connect();
    }

    if (base == WIFI_EVENT &&
        id == WIFI_EVENT_STA_DISCONNECTED) {
        wifi_connected = false;
        printf("WiFi disconnected. Reconnecting...\n");
        esp_wifi_connect();
    }

    if (base == IP_EVENT &&
        id == IP_EVENT_STA_GOT_IP) {
        wifi_connected = true;
        printf("WiFi Connected!\n");
    }
}

/* Wait for DHT22 signal */
static int wait_level(int level, int timeout)
{
    while (gpio_get_level(DHT_PIN) != level &&
           timeout > 0) {
        esp_rom_delay_us(1);
        timeout--;
    }

    return timeout;
}

/* Read DHT22 */
static int read_dht22(float *temperature,
                      float *humidity)
{
    uint8_t data[5] = {0};

    gpio_set_direction(DHT_PIN, GPIO_MODE_OUTPUT);
    gpio_set_level(DHT_PIN, 0);
    esp_rom_delay_us(1200);

    gpio_set_level(DHT_PIN, 1);
    esp_rom_delay_us(30);

    gpio_set_direction(DHT_PIN, GPIO_MODE_INPUT);
    gpio_pullup_en(DHT_PIN);

    if (!wait_level(0, 100)) return -1;
    if (!wait_level(1, 100)) return -1;
    if (!wait_level(0, 100)) return -1;

    for (int i = 0; i < 40; i++) {
        if (!wait_level(1, 100)) return -1;

        esp_rom_delay_us(40);

        if (gpio_get_level(DHT_PIN)) {
            data[i / 8] |=
                (1 << (7 - (i % 8)));
        }

        if (!wait_level(0, 100)) return -1;
    }

    if (data[4] !=
        (uint8_t)(data[0] + data[1] +
                  data[2] + data[3])) {
        return -1;
    }

    *humidity =
        ((data[0] << 8) | data[1]) / 10.0;

    int raw_temp =
        ((data[2] & 0x7F) << 8) | data[3];

    *temperature = raw_temp / 10.0;

    if (data[2] & 0x80) {
        *temperature = -*temperature;
    }

    return 0;
}

/* Store readings when MQTT is unavailable */
static void buffer_add(float temperature,
                       float humidity)
{
    if (buffer_count >= BUFFER_SIZE) {
        for (int i = 1; i < BUFFER_SIZE; i++) {
            offline_buffer[i - 1] =
                offline_buffer[i];
        }
        buffer_count--;
        printf("Buffer full. Oldest reading removed.\n");
    }

    offline_buffer[buffer_count].temperature =
        temperature;

    offline_buffer[buffer_count].humidity =
        humidity;

    buffer_count++;

    printf("Reading stored in offline buffer. Count: %d\n",
           buffer_count);
}

/* Send all bytes */
static int send_all(int sock,
                    const uint8_t *data,
                    int length)
{
    int sent = 0;

    while (sent < length) {
        int result = send(sock,
                          data + sent,
                          length - sent,
                          0);

        if (result <= 0) {
            return -1;
        }

        sent += result;
    }

    return 0;
}

/* Receive exact number of bytes */
static int receive_all(int sock,
                       uint8_t *data,
                       int length)
{
    int received = 0;

    while (received < length) {
        int result = recv(sock,
                          data + received,
                          length - received,
                          0);

        if (result <= 0) {
            return -1;
        }

        received += result;
    }

    return 0;
}

/* MQTT connection */
static int mqtt_connect(void)
{
    struct addrinfo hints = {0};
    struct addrinfo *result = NULL;

    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_STREAM;

    printf("Connecting to MQTT broker...\n");

    int error = getaddrinfo(
        MQTT_HOST, MQTT_PORT,
        &hints, &result);

    if (error != 0 || result == NULL) {
        printf("MQTT DNS lookup failed.\n");
        return -1;
    }

    int sock = socket(
        result->ai_family,
        result->ai_socktype,
        result->ai_protocol);

    if (sock < 0) {
        freeaddrinfo(result);
        printf("MQTT socket creation failed.\n");
        return -1;
    }

    struct timeval timeout = {
        .tv_sec = 4,
        .tv_usec = 0
    };

    setsockopt(sock, SOL_SOCKET,
               SO_RCVTIMEO,
               &timeout, sizeof(timeout));

    if (connect(sock, result->ai_addr,
                result->ai_addrlen) != 0) {
        printf("MQTT TCP connection failed.\n");
        close(sock);
        freeaddrinfo(result);
        return -1;
    }

    freeaddrinfo(result);

    const char *client_id = "ESP32_DHT22_Monitor";

    uint8_t packet[100];
    int id_length = strlen(client_id);

    int pos = 0;

    packet[pos++] = 0x10;
    packet[pos++] = 12 + id_length;

    packet[pos++] = 0x00;
    packet[pos++] = 0x04;

    packet[pos++] = 'M';
    packet[pos++] = 'Q';
    packet[pos++] = 'T';
    packet[pos++] = 'T';

    packet[pos++] = 0x04;
    packet[pos++] = 0x02;

    packet[pos++] = 0x00;
    packet[pos++] = 0x3C;

    packet[pos++] = 0x00;
    packet[pos++] = id_length;

    memcpy(&packet[pos], client_id, id_length);
    pos += id_length;

    if (send_all(sock, packet, pos) != 0) {
        close(sock);
        return -1;
    }

    uint8_t response[4];

    if (receive_all(sock, response, 4) != 0 ||
        response[0] != 0x20 ||
        response[1] != 0x02 ||
        response[3] != 0x00) {
        printf("MQTT broker rejected connection.\n");
        close(sock);
        return -1;
    }

    printf("MQTT Connected Successfully!\n");

    return sock;
}

/* Publish temperature and humidity */
static int mqtt_publish(float temperature,
                        float humidity)
{
    char payload[128];

    snprintf(payload, sizeof(payload),
             "{\"temperature\":%.1f,\"humidity\":%.1f}",
             temperature, humidity);

    int topic_length = strlen(MQTT_TOPIC);
    int payload_length = strlen(payload);

    int remaining = 2 + topic_length + payload_length;

    if (remaining >= 128) {
        return -1;
    }

    uint8_t packet[256];
    int pos = 0;

    packet[pos++] = 0x30;
    packet[pos++] = remaining;

    packet[pos++] = (topic_length >> 8) & 0xFF;
    packet[pos++] = topic_length & 0xFF;

    memcpy(&packet[pos], MQTT_TOPIC, topic_length);
    pos += topic_length;

    memcpy(&packet[pos], payload, payload_length);
    pos += payload_length;

    if (send_all(mqtt_socket, packet, pos) != 0) {
        return -1;
    }

    printf("MQTT Published: %s\n", payload);

    return 0;
}

/* Publish previously stored readings */
static void flush_buffer(void)
{
    while (buffer_count > 0 && mqtt_socket >= 0) {

        SensorData reading = offline_buffer[0];

        if (mqtt_publish(reading.temperature,
                         reading.humidity) != 0) {
            printf("Buffer publish failed.\n");
            close(mqtt_socket);
            mqtt_socket = -1;
            return;
        }

        for (int i = 1; i < buffer_count; i++) {
            offline_buffer[i - 1] =
                offline_buffer[i];
        }

        buffer_count--;

        printf("Stored reading published. Remaining: %d\n",
               buffer_count);
    }
}

void app_main(void)
{
    esp_err_t ret = nvs_flash_init();

    if (ret == ESP_ERR_NVS_NO_FREE_PAGES ||
        ret == ESP_ERR_NVS_NEW_VERSION_FOUND) {
        ESP_ERROR_CHECK(nvs_flash_erase());
        ret = nvs_flash_init();
    }

    ESP_ERROR_CHECK(ret);

    ESP_ERROR_CHECK(esp_netif_init());
    ESP_ERROR_CHECK(esp_event_loop_create_default());

    esp_netif_create_default_wifi_sta();

    wifi_init_config_t cfg = WIFI_INIT_CONFIG_DEFAULT();

    ESP_ERROR_CHECK(esp_wifi_init(&cfg));

    ESP_ERROR_CHECK(
        esp_event_handler_register(
            WIFI_EVENT,
            ESP_EVENT_ANY_ID,
            wifi_event,
            NULL));

    ESP_ERROR_CHECK(
        esp_event_handler_register(
            IP_EVENT,
            IP_EVENT_STA_GOT_IP,
            wifi_event,
            NULL));

    wifi_config_t wifi_config = {
        .sta = {
            .ssid = "Wokwi-GUEST",
            .password = "",
        },
    };

    ESP_ERROR_CHECK(
        esp_wifi_set_mode(WIFI_MODE_STA));

    ESP_ERROR_CHECK(
        esp_wifi_set_config(
            WIFI_IF_STA, &wifi_config));

    ESP_ERROR_CHECK(esp_wifi_start());

    printf("ESP32 Temperature Monitoring Started\n");

    int retry_count = 0;

    while (1) {

        float temperature = 0;
        float humidity = 0;

        if (read_dht22(&temperature, &humidity) == 0) {

            printf("Temperature: %.1f C | Humidity: %.1f %%\n",
                   temperature, humidity);

            if (mqtt_socket >= 0) {

                flush_buffer();

                if (mqtt_socket >= 0) {
                    if (mqtt_publish(temperature,
                                     humidity) != 0) {

                        printf("MQTT publish failed.\n");

                        close(mqtt_socket);
                        mqtt_socket = -1;

                        buffer_add(temperature, humidity);
                    }
                } else {
                    buffer_add(temperature, humidity);
                }

            } else {
                buffer_add(temperature, humidity);
            }

        } else {
            printf("DHT22 reading failed. Retrying...\n");
        }

        if (!wifi_connected) {

            if (mqtt_socket >= 0) {
                close(mqtt_socket);
                mqtt_socket = -1;
            }

            printf("Waiting for WiFi...\n");

        } else if (mqtt_socket < 0) {

            retry_count++;

            if (retry_count >= 2) {
                mqtt_socket = mqtt_connect();
                retry_count = 0;

                if (mqtt_socket >= 0) {
                    flush_buffer();
                }
            }
        }

        vTaskDelay(pdMS_TO_TICKS(2500));
    }
}
