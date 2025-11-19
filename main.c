#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/queue.h"
#include "freertos/semphr.h"
#include "esp_system.h"
#include "esp_log.h"
#include "esp_wifi.h"
#include "esp_event.h"
#include "nvs_flash.h"
#include "esp_task_wdt.h"
#include "driver/gpio.h"

#define LED_GPIO GPIO_NUM_2
#define QUEUE_LEN 10

typedef struct {
    char ssid[33];
    uint32_t ts;
} alert_msg_t;

static const char *TAG = "wifi_monitor_app";

static const char *secure_ssids_init[] = {
    "REDE_SEGURA_01",
    "REDE_SEGURA_02",
    "REDE_SEGURA_03",
    "REDE_SEGURA_04",
    "REDE_SEGURA_05"
};

static SemaphoreHandle_t ssid_mutex;
static const char **secure_ssids;
static size_t secure_ssids_count;

static QueueHandle_t alert_queue;

void wifi_init_sta(void)
{
    esp_netif_init();
    esp_event_loop_create_default();
    esp_netif_create_default_wifi_sta();
    wifi_init_config_t cfg = WIFI_INIT_CONFIG_DEFAULT();
    esp_wifi_init(&cfg);
    wifi_config_t wifi_config = {0};
    esp_wifi_set_mode(WIFI_MODE_STA);
    esp_wifi_start();
}

void logger_task(void *pv)
{
    esp_task_wdt_add(NULL);
    alert_msg_t msg;
    for (;;) {
        if (xQueueReceive(alert_queue, &msg, pdMS_TO_TICKS(5000)) == pdTRUE) {
            ESP_LOGI(TAG, "ALERTA: conectado a SSID nao autorizada: %s timestamp=%u", msg.ssid, msg.ts);
        }
        esp_task_wdt_reset();
        vTaskDelay(pdMS_TO_TICKS(100));
    }
}

void alert_handler_task(void *pv)
{
    esp_task_wdt_add(NULL);
    alert_msg_t msg;
    gpio_config_t io_conf = {
        .mode = GPIO_MODE_OUTPUT,
        .pin_bit_mask = (1ULL<<LED_GPIO),
        .pull_down_en = GPIO_PULLDOWN_DISABLE,
        .pull_up_en = GPIO_PULLUP_DISABLE,
        .intr_type = GPIO_INTR_DISABLE
    };
    gpio_config(&io_conf);
    for (;;) {
        if (xQueueReceive(alert_queue, &msg, portMAX_DELAY) == pdTRUE) {
            for (int i = 0; i < 6; ++i) {
                gpio_set_level(LED_GPIO, 1);
                vTaskDelay(pdMS_TO_TICKS(150));
                gpio_set_level(LED_GPIO, 0);
                vTaskDelay(pdMS_TO_TICKS(150));
            }
            ESP_LOGW(TAG, "Handler acionado para SSID: %s", msg.ssid);
        }
        esp_task_wdt_reset();
    }
}

void wifi_monitor_task(void *pv)
{
    esp_task_wdt_add(NULL);
    for (;;) {
        wifi_ap_record_t ap_info;
        esp_err_t r = esp_wifi_sta_get_ap_info(&ap_info);
        if (r == ESP_OK) {
            char current_ssid[33] = {0};
            memcpy(current_ssid, ap_info.ssid, sizeof(ap_info.ssid));
            BaseType_t ok = pdFALSE;
            if (xSemaphoreTake(ssid_mutex, pdMS_TO_TICKS(200)) == pdTRUE) {
                for (size_t i = 0; i < secure_ssids_count; ++i) {
                    if (strcmp(current_ssid, secure_ssids[i]) == 0) {
                        ok = pdTRUE;
                        break;
                    }
                }
                xSemaphoreGive(ssid_mutex);
            }
            if (ok == pdFALSE) {
                alert_msg_t *am = malloc(sizeof(alert_msg_t));
                if (am) {
                    strncpy(am->ssid, current_ssid, sizeof(am->ssid)-1);
                    am->ts = (uint32_t)esp_log_timestamp();
                    if (xQueueSend(alert_queue, am, pdMS_TO_TICKS(100)) != pdTRUE) {
                        free(am);
                    } else {
                        free(am);
                    }
                }
            }
        } else {
            esp_wifi_connect();
        }
        esp_task_wdt_reset();
        vTaskDelay(pdMS_TO_TICKS(2000));
    }
}

void app_main(void)
{
    nvs_flash_init();
    wifi_init_sta();
    ssid_mutex = xSemaphoreCreateMutex();
    secure_ssids_count = sizeof(secure_ssids_init)/sizeof(secure_ssids_init[0]);
    secure_ssids = malloc(sizeof(char*) * secure_ssids_count);
    for (size_t i = 0; i < secure_ssids_count; ++i) secure_ssids[i] = secure_ssids_init[i];
    alert_queue = xQueueCreate(QUEUE_LEN, sizeof(alert_msg_t));
    esp_task_wdt_init(10, true);
    xTaskCreate(logger_task, "logger_task", 4096, NULL, 1, NULL);
    xTaskCreate(alert_handler_task, "alert_task", 4096, NULL, 2, NULL);
    xTaskCreate(wifi_monitor_task, "wifi_monitor", 4096, NULL, 3, NULL);
}
