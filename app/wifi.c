#include <stdint.h>
#include <stdio.h>
#include <stdbool.h>
#include <string.h>
#include "FreeRTOS.h"
#include "task.h"
#include "esp_at.h"
#include "page.h"
#include "wifi.h"
#include "bl24c02.h"
#include "key_desc.h"
#include "key.h"
#include "wifi_store.h"
#include "city_store.h"
#include "storage.h"
#include "app.h"

struct key_desc key0 = {
    .port          = GPIOA,
    .pin           = GPIO_Pin_0,
    .exti_port_src = EXTI_PortSourceGPIOA,
    .exti_pin_src  = EXTI_PinSource0,
    .exti_line     = EXTI_Line0,
    .irqn          = EXTI0_IRQn,
    .func          = NULL
};

static void uart_read_line(char *buf, uint16_t max_len)
{
    USART_ITConfig(USART1, USART_IT_RXNE, DISABLE);
    for (uint16_t i = 0; i < max_len - 1; i++)
    {
        while (USART_GetFlagStatus(USART1, USART_FLAG_RXNE) == RESET);
        char c = (char)USART_ReceiveData(USART1);
        if (c == '\r' || c == '\n') { buf[i] = '\0'; printf("\r\n"); break; }
        buf[i] = c;
        printf("%c", c);
    }
    USART_ClearFlag(USART1, USART_FLAG_RXNE);
    USART_ITConfig(USART1, USART_IT_RXNE, ENABLE);
}

static void wifi_do_config(void)
{
    static char ssid[33];
    static char password[65];
    printf("=== \xbd\xf8\xc8\xeb\xc5\xe4\xcd\xf8?? ===\r\n");
    printf("\xc7\xeb\xca\xe4\xc8\xebSSID: ");
    uart_read_line(ssid, sizeof(ssid));
    printf("\r\n\xc7\xeb\xca\xe4\xc8\xeb\xc3\xdc\xc2\xeb: ");
    uart_read_line(password, sizeof(password));
    printf("\r\n");
    if (wifi_store_add(ssid, password))
        printf("[WIFI] config saved to Flash\n");
    else
        printf("[WIFI] config save failed\n");
}

static bool wifi_is_config_mode(void)
{
    if (!key_read(&key0)) return false;
    for (uint8_t i = 0; i < 30; i++)
    {
        vTaskDelay(pdMS_TO_TICKS(100));
        if (!key_read(&key0)) return false;
    }
    return true;
}


/*
 * wifi_reconnect -- called from wifi_update() when disconnection is detected.
 * Unlike wifi_connect_best(), this does NOT scan (faster) and does NOT call
 * vTaskDelete on failure (safe to call from workqueue task).
 */
/*
 * wifi_reconnect_check -- called from a dedicated 15-second timer.
 * Runs in workqueue task (NOT timer task).
 * Checks connectivity and reconnects if needed.
 * Does NOT call vTaskDelete -- safe to call repeatedly.
 */
void wifi_reconnect_check(void)
{
    /* Fast check: already connected? */
    int state = esp_at_get_cwstate();
    if (state == 2) return;

    printf("[WIFI] not connected (state=%d), reconnecting...\n", state);

    /* Step 1: try last-used AP directly (no scan, faster) */
    int idx = wifi_store_get_current();
    wifi_entry_t entry = { 0 };
    if (wifi_store_get(idx, &entry))
    {
        printf("[WIFI] trying last AP: %s\n", entry.ssid);
        esp_at_connect_wifi(entry.ssid, entry.password, NULL);
        for (uint32_t t = 0; t < 8000; t += 200)
        {
            vTaskDelay(pdMS_TO_TICKS(200));
            if (esp_at_get_cwstate() == 2)
            {
                printf("[WIFI] reconnected: %s\n", entry.ssid);
                return;
            }
            if (esp_at_get_cwstate() == 4) break;  /* failed fast */
        }
    }

    /* Step 2: scan and pick best known AP */
    printf("[WIFI] scanning for best AP...\n");
    idx = wifi_store_pick_best();
    if (idx < 0)
    {
        printf("[WIFI] no known AP in range\n");
        return;
    }
    if (!wifi_store_get(idx, &entry)) return;

    printf("[WIFI] connecting to %s (scan best)\n", entry.ssid);
    esp_at_connect_wifi(entry.ssid, entry.password, NULL);
    for (uint32_t t = 0; t < 10000; t += 200)
    {
        vTaskDelay(pdMS_TO_TICKS(200));
        if (esp_at_get_cwstate() == 2)
        {
            printf("[WIFI] reconnected via scan: %s\n", entry.ssid);
            wifi_store_set_current(idx);
            return;
        }
        if (esp_at_get_cwstate() == 4) break;
    }
    printf("[WIFI] reconnect failed, will retry in 15s\n");
}

#define WIFI_MAX_RETRIES    5
#define WIFI_RETRY_MS       10000
#define WIFI_RETRY_DELAY_MS 3000

void wifi_wait_connect(const char *ssid, const char *password)
{
    for (int retry = 0; retry < WIFI_MAX_RETRIES; retry++)
    {
        if (retry == 0) printf("[WIFI] connecting...\n");
        else            printf("[WIFI] retry %d/%d...\n", retry, WIFI_MAX_RETRIES - 1);

        esp_at_connect_wifi(ssid, password, NULL);

        for (uint32_t t = 0; t < WIFI_RETRY_MS; t += 100)
        {
            vTaskDelay(pdMS_TO_TICKS(100));
            int state = esp_at_get_cwstate();
            if (state == 2)
            {
                esp_wifi_info_t wifi_info = { 0 };
                esp_at_get_wifi_info(&wifi_info);
                printf("[WIFI] Connected on attempt %d\n", retry + 1);
                printf("[WIFI] SSID: %s, BSSID: %s, Channel: %d, RSSI: %d\n",
                    wifi_info.ssid, wifi_info.bssid, wifi_info.channel, wifi_info.rssi);
                int used = wifi_store_find(wifi_info.ssid);
                if (used >= 0) wifi_store_set_current(used);
                return;
            }
            else if (state == 4)
            {
                printf("[WIFI] CWSTATE=4 (failed), skip to retry\n");
                break;
            }
        }
        printf("[WIFI] attempt %d failed, waiting %d s before retry...\n",
               retry + 1, WIFI_RETRY_DELAY_MS / 1000);
        vTaskDelay(pdMS_TO_TICKS(WIFI_RETRY_DELAY_MS));
    }
    printf("[WIFI] Connection failed after %d attempts\n", WIFI_MAX_RETRIES);
    error_page_display("wireless connect failed");
    vTaskDelete(NULL);
}

void wifi_connect_best(void)
{
    int idx = wifi_store_pick_best();

    if (idx < 0)
    {
        if (wifi_store_count() == 0)
        {
            /* First boot: no WiFi ever saved, go straight to config */
            printf("[WIFI] no WiFi saved, entering config mode...\n");
            wifi_do_config();
            idx = wifi_store_pick_best();
            if (idx < 0)
            {
                error_page_display("wifi connect failed");
                vTaskDelete(NULL);
                return;
            }
        }
        else
        {
            printf("[WIFI] saved APs not in range\n");
            error_page_display("wifi not in range");
            vTaskDelete(NULL);
            return;
        }
    }

    wifi_entry_t entry = { 0 };
    if (!wifi_store_get(idx, &entry))
    {
        error_page_display("wifi store error");
        vTaskDelete(NULL);
        return;
    }
    wifi_wait_connect(entry.ssid, entry.password);
}

void wifi_init(void)
{
    key_init(&key0);
    storage_init();
    wifi_store_init();
    city_store_init();

    if (wifi_is_config_mode())
        wifi_do_config();

    if (!esp_at_init())   { printf("[AT] init failed\n");   goto err; }
    printf("[AT] inited\n");
    if (!esp_at_wifi_init()) { printf("[WIFI] init failed\n"); goto err; }
    printf("[WIFI] inited\n");
    if (!esp_at_sntp_init()) { printf("[SNTP] init failed\n"); goto err; }
    printf("[SNTP] inited\n");

    wifi_connect_best();
    return;
err:
    error_page_display("wireless init failed");
    vTaskDelete(NULL);
}

void wifi_update(void)
{
    static esp_wifi_info_t last_info = { 0 };
    esp_wifi_info_t info = { 0 };
    if (!esp_at_get_wifi_info(&info)) return;

    bool state_changed = (last_info.connected != info.connected);
    bool ssid_changed  = (info.connected &&
                          strncmp(info.ssid, last_info.ssid, sizeof(info.ssid)) != 0);
    memcpy(&last_info, &info, sizeof(esp_wifi_info_t));
    if (!state_changed && !ssid_changed) return;

    if (info.connected)
    {
        if (state_changed || ssid_changed)
        {
            printf("[WIFI] connected to %s\n", info.ssid);
            printf("[WIFI] SSID: %s, BSSID: %s, Channel: %d, RSSI: %d\n",
                   info.ssid, info.bssid, info.channel, info.rssi);
        }
    }
    else
    {
        if (state_changed)
            printf("[WIFI] disconnected from %s\n", last_info.ssid);
        /* Reconnect is handled by wifi_reconnect_check() timer, not here */
    }
}

const char *wifi_get_ssid(void)
{
    static esp_wifi_info_t info = { 0 };
    if (esp_at_get_wifi_info(&info) && info.connected)
        return info.ssid;
    return NULL;
}

void wifi_check_key_events(void)
{
    if (!key_read(&key0)) return;
    vTaskDelay(pdMS_TO_TICKS(50));
    if (!key_read(&key0)) return;

    uint32_t held_ms = 0;
    while (key_read(&key0) && held_ms < 3100)
    { vTaskDelay(pdMS_TO_TICKS(50)); held_ms += 50; }

    if (held_ms >= 3000)
    {
        printf("[KEY] long press -> config mode\n");
        wifi_do_config();
        /* Config saved to Flash. Do NOT reconnect here -- the current
         * connection stays active. New WiFi takes effect on next reboot. */
        printf("[KEY] config saved, reboot to connect to new WiFi\n");
    }
    else
    {
        int new_idx = city_store_next();
        if (new_idx >= 0)
        {
            city_entry_t city = { 0 };
            city_store_get(new_idx, &city);
            printf("[KEY] city -> [%d] %s\n", new_idx, city.name);
            app_notify_city_changed();
        }
    }
}
