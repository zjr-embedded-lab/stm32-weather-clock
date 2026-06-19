#ifndef __ESP_AT_H__
#define __ESP_AT_H__

#include <stdbool.h>
#include <stdint.h>

typedef struct
{
	char ssid[64];
	char bssid[18];
	int channel;
	int rssi;
	bool connected;
} esp_wifi_info_t;

typedef struct
{
    uint16_t year;
    uint8_t month;
    uint8_t day;
    uint8_t hour;
    uint8_t minute;
    uint8_t second;
    uint8_t weekday;
} esp_date_time_t;

bool esp_at_init(void);
bool esp_at_wifi_init(void);
bool esp_at_connect_wifi(const char *ssid, const char *pwd, const char *mac);

/* AT+CWLAP scan result */
#define ESP_SCAN_MAX  10
typedef struct {
    char ssid[64];
    int  rssi;
} esp_ap_info_t;

/* Scan nearby APs, fill ap_list[], return number found (0 on error) */
int esp_at_scan_wifi(esp_ap_info_t *ap_list, int max_count);
bool esp_at_get_wifi_info(esp_wifi_info_t *info);
/* Returns raw CWSTATE: 0=idle 1=no-IP 2=connected 3=connecting 4=failed  -1=err */
int  esp_at_get_cwstate(void);
bool wifi_is_connected(void);
bool esp_at_sntp_init(void);
bool esp_at_sntp_get_time(esp_date_time_t *date);
const char *esp_at_http_get(const char *url);

/* Low-level AT command interface (used by ota.c) */
bool        esp_at_write_command(const char *command, uint32_t timeout_ms);
const char *esp_at_get_response(void);
void        esp_at_send_raw(const char *cmd);

/* HTTP streaming API for OTA binary download */
void esp_at_stream_start(void (*cb)(const uint8_t *data, uint32_t len));
bool esp_at_stream_wait(uint32_t timeout_ms);
bool esp_at_stream_is_done(void);
bool esp_at_stream_is_ok(void);
void esp_at_stream_stop(void);

#endif /* __ESP_AT_H__ */
