#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include "FreeRTOS.h"
#include "task.h"
#include "timers.h"
#include "workqueue.h"
#include "ota.h"
#include "rtc.h"
#include "aht20.h"
#include "esp_at.h"
#include "weather.h"
#include "page.h"
#include "app.h"
#include "config.h"
#include "city_store.h"
#include "wifi_store.h"
#include "wifi.h"
#include "cmd.h"

#define MILLISECONDS(x) (x)
#define SECONDS(x)      MILLISECONDS((x) * 1000)
#define MINUTES(x)      SECONDS((x) * 60)
#define HOURS(x)        MINUTES((x) * 60)
#define DAYS(x)          HOURS((x) * 24)

#define TIME_SYNC_INTERVAL          HOURS(1)
#define WIFI_UPDATE_INTERVAL        SECONDS(5)
#define TIME_UPDATE_INTERVAL        SECONDS(1)
#define INNER_UPDATE_INTERVAL       SECONDS(3)
#define OUTDOOR_UPDATE_INTERVAL     MINUTES(1)


static TimerHandle_t time_sync_timer;
static TimerHandle_t wifi_update_timer;
static TimerHandle_t time_update_timer;
static TimerHandle_t inner_update_timer;
static TimerHandle_t outdoor_update_timer;
static TimerHandle_t key_check_timer;
static TimerHandle_t wifi_reconnect_timer;

static void time_sync(void)
{
    if (g_ota_in_progress) return;
    uint32_t restart_sync_delay = TIME_SYNC_INTERVAL;
    rtc_date_time_t rtc_date = { 0 };

    esp_date_time_t esp_date = { 0 };
    if (!esp_at_sntp_get_time(&esp_date))
    {
        printf("[SNTP] get time failed\n");
        restart_sync_delay = SECONDS(1);
        goto err;
    }
    
    if (esp_date.year < 2000)
    {
        printf("[SNTP] invalid date formate\n");
        restart_sync_delay = SECONDS(1);
        goto err;
    }
    
    printf("[SNTP] sync time: %04u-%02u-%02u %02u:%02u:%02u (%d)\n",
        esp_date.year, esp_date.month, esp_date.day,
        esp_date.hour, esp_date.minute, esp_date.second, esp_date.weekday);
    
    rtc_date.year = esp_date.year;
    rtc_date.month = esp_date.month;
    rtc_date.day = esp_date.day;
    rtc_date.hour = esp_date.hour;
    rtc_date.minute = esp_date.minute;
    rtc_date.second = esp_date.second;
    rtc_date.weekday = esp_date.weekday;
    rtc_set_time(&rtc_date);
    
err:
    xTimerChangePeriod(time_sync_timer, pdMS_TO_TICKS(restart_sync_delay), 0);
}

static void wifi_update(void)
{
    if (g_ota_in_progress) return;
    static esp_wifi_info_t last_info = { 0 };

    esp_wifi_info_t info = { 0 };
    if (!esp_at_get_wifi_info(&info))
    {
        printf("[AT] wifi info get failed\n");
        return;
    }

    /* Fix: original code had two separate checks that created a dead branch:
     *   1) memcmp != 0 (RSSI changed) -> falls through
     *   2) connected == connected -> return  <- blocks SSID-change case too
     * Result: switching APs (connected->connected, different SSID) was silently
     * ignored and the screen never updated the SSID.
     * Fix: only redraw when connection *state* or *SSID* actually changed.
     * Always update the cache so RSSI drift doesn't trigger redraws. */
    bool state_changed = (last_info.connected != info.connected);
    bool ssid_changed  = (info.connected &&
                          strncmp(info.ssid, last_info.ssid, sizeof(info.ssid)) != 0);

    /* Always update cache (so RSSI drift doesn't keep triggering) */
    memcpy(&last_info, &info, sizeof(esp_wifi_info_t));

    if (!state_changed && !ssid_changed)
        return;

    if (info.connected)
    {
        printf("[WIFI] connected to %s\n", info.ssid);
        printf("[WIFI] SSID: %s, BSSID: %s, Channel: %d, RSSI: %d\n",
                info.ssid, info.bssid, info.channel, info.rssi);
        main_page_redraw_wifi_ssid(info.ssid);
    }
    else
    {
        printf("[WIFI] disconnected from %s\n", last_info.ssid);
        main_page_redraw_wifi_ssid("wifi lost");
    }
}

static void time_update(void)
{
    if (g_ota_in_progress) return;
    static rtc_date_time_t last_date = { 0 };
    
    rtc_date_time_t date;
    rtc_get_time(&date);
    
    if (date.year < 2020)
    {
        return;
    }
    
    if (memcmp(&date, &last_date, sizeof(rtc_date_time_t)) == 0)
    {
        return;
    }
    
    memcpy(&last_date, &date, sizeof(rtc_date_time_t));
    main_page_redraw_time(&date);
    main_page_redraw_date(&date);
}

static void inner_update(void)
{
    if (g_ota_in_progress) return;
    /* INT32_MIN as sentinel: guarantees first reading always redraws */
    static int last_t_int = INT32_MIN;
    static int last_h_int = INT32_MIN;

    if (!aht20_start_measurement())
    {
        printf("[AHT20] start measurement failed\n");
        return;
    }

    if (!aht20_wait_for_measurement())
    {
        printf("[AHT20] wait for measurement failed\n");
        return;
    }

    float temperature = 0.0f, humidity = 0.0f;

    if (!aht20_read_measurement(&temperature, &humidity))
    {
        printf("[AHT20] read measurement failed\n");
        return;
    }

    /* Fix: display uses %2.0f (rounds to int). Compare rounded ints instead
     * of floats -- AHT20 always has ~0.01 noise so float== almost never
     * matched; the skip-redraw path never actually fired before. */
    int t_int = (int)(temperature + 0.5f);
    int h_int = (int)(humidity    + 0.5f);

    /* Check again: OTA may have started during AHT20 measurement */
    if (g_ota_in_progress) return;

    if (t_int == last_t_int && h_int == last_h_int)
        return;

    printf("[AHT20] Temperature: %.1f (%d), Humidity: %.1f (%d)\n",
           temperature, t_int, humidity, h_int);

    /* Redraw each field independently, only if its value changed */
    if (t_int != last_t_int)
    {
        last_t_int = t_int;
        main_page_redraw_inner_temperature(temperature);
    }
    if (h_int != last_h_int)
    {
        last_h_int = h_int;
        main_page_redraw_inner_humidity(humidity);
    }
}

/* set to true by city_store_next() wrapper to force immediate weather refresh */
static volatile bool g_city_changed = false;

/* Forward declarations */
static void app_work(void *param);
static void outdoor_update(void);

static const char *city_display_name_utf8(const city_entry_t *city)
{
    if (city == NULL) return "--";
    if (strcmp(city->location, "wuhan") == 0)     return "\xE6\xAD\xA6\xE6\xB1\x89";
    if (strcmp(city->location, "beijing") == 0)   return "\xE5\x8C\x97\xE4\xBA\xAC";
    if (strcmp(city->location, "shanghai") == 0)  return "\xE4\xB8\x8A\xE6\xB5\xB7";
    if (strcmp(city->location, "guangzhou") == 0) return "\xE5\xB9\xBF\xE5\xB7\x9E";
    if (strcmp(city->location, "shenzhen") == 0)  return "\xE6\xB7\xB1\xE5\x9C\xB3";
    return city->name;
}

void app_notify_city_changed(void)
{
    g_city_changed = true;
    /* Immediately trigger a weather refresh instead of waiting up to 1 minute */
    workqueue_run(app_work, outdoor_update);
}

static void outdoor_update(void)
{
    if (g_ota_in_progress) return;
    static weather_info_t last_weather = { 0 };
    static int           last_city_idx = -1;

    /* city switched? force refresh and clear dedup cache */
    int cur_city = city_store_current();
    if (g_city_changed || cur_city != last_city_idx)
    {
        memset(&last_weather, 0, sizeof(last_weather));
        last_city_idx = cur_city;
        g_city_changed = false;
    }

    
    weather_info_t weather = { 0 };
    char weather_url[256];
    /* Step5: get current city from city_store instead of hardcoded config */
    city_entry_t city = { 0 };
    if (!city_store_get_current(&city))
        strncpy(city.location, WEATHER_LOCATION, sizeof(city.location) - 1);

    snprintf(weather_url, sizeof(weather_url),
        "https://api.seniverse.com/v3/weather/now.json?key=%s&location=%s&language=%s&unit=%s",
        WEATHER_API_KEY, city.location, WEATHER_LANGUAGE, WEATHER_UNIT);
    const char *weather_http_response = esp_at_http_get(weather_url);
    if (weather_http_response == NULL)
    {
        printf("[WEATHER] http error\n");
        return;
    }
    
    if (!parse_seniverse_response(weather_http_response, &weather))
    {
        printf("[WEATHER] parse failed\n");
        return;
    }
    
    if (memcmp(&last_weather, &weather, sizeof(weather_info_t)) == 0)
    {
        return;
    }
    
    memcpy(&last_weather, &weather, sizeof(weather_info_t));
    printf("[WEATHER] %s, %s, %.1f\n", weather.city, weather.weather, weather.temperature);
	printf("[WEATHER] code = %d, text = %s\n", weather.weather_code, weather.weather);

	
    /* Check again: OTA may have started during HTTP request */
    if (g_ota_in_progress) return;

    main_page_redraw_outdoor_city(city_display_name_utf8(&city));
    main_page_redraw_outdoor_temperature(weather.temperature);
    main_page_redraw_outdoor_weather_icon(weather.weather_code);
}

typedef void (*app_job_t)(void);

static void app_work(void *param)
{
    app_job_t job = (app_job_t)param;
    job();
}

static void work_timer_cb(TimerHandle_t timer)
{
    app_job_t job = (app_job_t)pvTimerGetTimerID(timer);
    workqueue_run(app_work, job);
}

static void app_timer_cb(TimerHandle_t timer)
{
    app_job_t job = (app_job_t)pvTimerGetTimerID(timer);
    job();
}

/* Stop all UI update timers (called by OTA before drawing OTA screen) */
void app_suspend_ui(void)
{
    xTimerStop(time_update_timer,   0);
    xTimerStop(time_sync_timer,     0);
    xTimerStop(wifi_update_timer,   0);
    xTimerStop(inner_update_timer,  0);
    xTimerStop(outdoor_update_timer,0);
    xTimerStop(key_check_timer,     0);
    xTimerStop(wifi_reconnect_timer,0);
    /* Wait for any in-flight workqueue item to finish */
    vTaskDelay(pdMS_TO_TICKS(300));
}

void app_init(void)
{
    time_update_timer = xTimerCreate("time update", pdMS_TO_TICKS(TIME_UPDATE_INTERVAL), pdTRUE, time_update, app_timer_cb);
    time_sync_timer = xTimerCreate("time sync", pdMS_TO_TICKS(200), pdFALSE, time_sync, work_timer_cb);
    wifi_update_timer = xTimerCreate("wifi update", pdMS_TO_TICKS(WIFI_UPDATE_INTERVAL), pdTRUE, wifi_update, work_timer_cb);
    inner_update_timer = xTimerCreate("inner upadte", pdMS_TO_TICKS(INNER_UPDATE_INTERVAL), pdTRUE, inner_update, work_timer_cb);
    outdoor_update_timer = xTimerCreate("outdoor update", pdMS_TO_TICKS(OUTDOOR_UPDATE_INTERVAL), pdTRUE, outdoor_update, work_timer_cb);

    workqueue_run(app_work, time_sync);
    workqueue_run(app_work, wifi_update);
    workqueue_run(app_work, inner_update);
    workqueue_run(app_work, outdoor_update);
    
    xTimerStart(time_update_timer, 0);
    xTimerStart(time_sync_timer, 0);
    xTimerStart(wifi_update_timer, 0);
    xTimerStart(inner_update_timer, 0);
    xTimerStart(outdoor_update_timer, 0);

    /* PA0 short/long press detection every 200ms */
    /* Use work_timer_cb so key detection runs in workqueue task,
     * NOT in the timer service task (which must never block). */
    key_check_timer = xTimerCreate("key check", pdMS_TO_TICKS(200), pdTRUE,
                                   wifi_check_key_events, work_timer_cb);
    xTimerStart(key_check_timer, 0);

    /* Dedicated reconnect timer: every 15s checks connectivity
     * and reconnects to best known AP if disconnected. */
    wifi_reconnect_timer = xTimerCreate("wifi reconnect", pdMS_TO_TICKS(15000),
                                        pdTRUE, wifi_reconnect_check, work_timer_cb);
    xTimerStart(wifi_reconnect_timer, pdMS_TO_TICKS(20000));

    /* Step 6: serial command interface */
    cmd_init();
}
