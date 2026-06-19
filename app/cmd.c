#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include <stdbool.h>
#include "FreeRTOS.h"
#include "task.h"
#include "queue.h"
#include "console.h"
#include "wifi_store.h"
#include "city_store.h"
#include "app.h"
#include "lv_port_disp.h"
#include "cmd.h"
#include "ota.h"

/* ======================================================================
 * 串口输入缓冲 -> 行队列
 * ====================================================================== */
#define CMD_MAX_LEN     128     /* 单条命令最大字节数 */
#define CMD_QUEUE_DEPTH 4       /* 最多缓存 4 条未处理命令 */

static QueueHandle_t cmd_queue;

/* 在 ISR 里每收到一个字节就调用，积累成行后入队 */
static void cmd_on_byte(uint8_t byte)
{
    static char  buf[CMD_MAX_LEN];
    static int   pos = 0;

    /* 串口助手通常发 \r\n，两者都当行结束符 */
    if (byte == '\r' || byte == '\n')
    {
        if (pos > 0)
        {
            buf[pos] = '\0';
            /* 从 ISR 往队列里放，不阻塞 */
            BaseType_t woken = pdFALSE;
            xQueueSendFromISR(cmd_queue, buf, &woken);
            portYIELD_FROM_ISR(woken);
            pos = 0;
        }
        return;
    }

    /* 退格键 */
    if (byte == 0x7F || byte == 0x08)
    {
        if (pos > 0) pos--;
        return;
    }

    if (pos < CMD_MAX_LEN - 1)
        buf[pos++] = (char)byte;
}

/* ======================================================================
 * 命令解析工具
 * ====================================================================== */

/* 从 str 里提取第 n 个（0-based）空格分隔的 token，写入 out（最多 max_len） */
static bool get_token(const char *str, int n, char *out, int max_len)
{
    int token = 0;
    const char *p = str;

    while (*p)
    {
        /* 跳过空格 */
        while (*p == ' ') p++;
        if (!*p) break;

        const char *start = p;
        while (*p && *p != ' ') p++;

        if (token == n)
        {
            int len = (int)(p - start);
            if (len >= max_len) len = max_len - 1;
            memcpy(out, start, len);
            out[len] = '\0';
            return true;
        }
        token++;
    }
    return false;
}

/* ======================================================================
 * wifi 子命令
 * ====================================================================== */
static void cmd_wifi(const char *line)
{
    char sub[16];
    if (!get_token(line, 1, sub, sizeof(sub)))
    {
        printf("Usage: wifi list|add|del|clear\r\n");
        return;
    }

    if (strcmp(sub, "list") == 0)
    {
        int count = wifi_store_count();
        int current = wifi_store_get_current();
        printf("Saved WiFi (%d/%d):\r\n", count, WIFI_STORE_MAX);
        for (int i = 0; i < WIFI_STORE_MAX; i++)
        {
            wifi_entry_t e;
            if (wifi_store_get(i, &e))
                printf("  [%d]%s %s\r\n", i, (i == current) ? "*" : " ", e.ssid);
        }
        if (count == 0)
            printf("  (none)\r\n");
    }
    else if (strcmp(sub, "add") == 0)
    {
        char ssid[WIFI_SSID_LEN];
        char pwd[WIFI_PASSWORD_LEN];
        if (!get_token(line, 2, ssid, sizeof(ssid)) ||
            !get_token(line, 3, pwd,  sizeof(pwd)))
        {
            printf("Usage: wifi add <ssid> <password>\r\n");
            return;
        }
        if (wifi_store_add(ssid, pwd))
            printf("OK: added/updated '%s'\r\n", ssid);
        else
            printf("ERR: add failed (full?)\r\n");
    }
    else if (strcmp(sub, "del") == 0)
    {
        char idx_s[8];
        if (!get_token(line, 2, idx_s, sizeof(idx_s)))
        {
            printf("Usage: wifi del <index>\r\n");
            return;
        }
        int idx = atoi(idx_s);
        wifi_entry_t e;
        if (!wifi_store_get(idx, &e))
        {
            printf("ERR: no entry at [%d]\r\n", idx);
            return;
        }
        if (wifi_store_delete(idx))
            printf("OK: deleted [%d] %s\r\n", idx, e.ssid);
        else
            printf("ERR: delete failed\r\n");
    }
    else if (strcmp(sub, "clear") == 0)
    {
        if (wifi_store_clear_all())
            printf("OK: all WiFi deleted\r\n");
        else
            printf("ERR: clear failed\r\n");
    }
    else
    {
        printf("Unknown: wifi %s\r\n", sub);
    }
}

/* ======================================================================
 * city 子命令
 * ====================================================================== */
static void cmd_city(const char *line)
{
    char sub[16];
    if (!get_token(line, 1, sub, sizeof(sub)))
    {
        printf("Usage: city list|add|del|switch\r\n");
        return;
    }

    if (strcmp(sub, "list") == 0)
    {
        int count = city_store_count();
        int current = city_store_current();
        printf("Saved cities (%d/%d):\r\n", count, CITY_STORE_MAX);
        for (int i = 0; i < CITY_STORE_MAX; i++)
        {
            city_entry_t e;
            if (city_store_get(i, &e))
                printf("  [%d]%s %-12s (%s)\r\n",
                       i, (i == current) ? "*" : " ", e.name, e.location);
        }
    }
    else if (strcmp(sub, "add") == 0)
    {
        char name[CITY_NAME_LEN];
        char loc[CITY_LOCATION_LEN];
        if (!get_token(line, 2, name, sizeof(name)) ||
            !get_token(line, 3, loc,  sizeof(loc)))
        {
            printf("Usage: city add <name> <location>\r\n");
            printf("  e.g. city add Guangzhou guangzhou\r\n");
            printf("  e.g. city add Shenzhen shenzhen\r\n");
            return;
        }
        if (city_store_add(name, loc))
            printf("OK: added '%s' (%s)\r\n", name, loc);
        else
            printf("ERR: add failed (full?)\r\n");
    }
    else if (strcmp(sub, "del") == 0)
    {
        char idx_s[8];
        if (!get_token(line, 2, idx_s, sizeof(idx_s)))
        {
            printf("Usage: city del <index>\r\n");
            return;
        }
        int idx = atoi(idx_s);
        city_entry_t e;
        if (!city_store_get(idx, &e))
        {
            printf("ERR: no entry at [%d]\r\n", idx);
            return;
        }
        if (city_store_delete(idx))
            printf("OK: deleted [%d] %s\r\n", idx, e.name);
        else
            printf("ERR: delete failed (last city?)\r\n");
    }
    else if (strcmp(sub, "switch") == 0)
    {
        char idx_s[8];
        if (!get_token(line, 2, idx_s, sizeof(idx_s)))
        {
            printf("Usage: city switch <index>\r\n");
            return;
        }
        int idx = atoi(idx_s);
        city_entry_t e;
        if (!city_store_get(idx, &e))
        {
            printf("ERR: no entry at [%d]\r\n", idx);
            return;
        }
        city_store_set_current(idx);
        app_notify_city_changed();
        printf("OK: switched to [%d] %s\r\n", idx, e.name);
    }
    else
    {
        printf("Unknown: city %s\r\n", sub);
    }
}

/* ======================================================================
 * help
 * ====================================================================== */
static void cmd_help(void)
{
    printf("\r\n=== WeatherClock Commands ===\r\n");
    printf("  wifi list              - show saved WiFi\r\n");
    printf("  wifi add <ssid> <pwd>  - add/update WiFi\r\n");
    printf("  wifi del <n>           - delete WiFi[n]\r\n");
    printf("  wifi clear             - delete all WiFi\r\n");
    printf("\r\n");
    printf("  city list              - show saved cities\r\n");
    printf("  city add <name> <loc>  - add city\r\n");
    printf("  city del <n>           - delete city[n]\r\n");
    printf("  city switch <n>        - switch to city[n]\r\n");
    printf("\r\n");
    printf("  help                   - show this help\r\n");
    printf("  mem                    - show runtime memory stats\r\n");
    printf("\r\n");
    printf("  ota <url>              - OTA firmware upgrade\r\n");
    printf("    e.g. ota http://192.168.1.100/firmware.bin\r\n");
    printf("=============================\r\n");
}

static void cmd_mem(void)
{
    uint32_t uptime_s = xTaskGetTickCount() / configTICK_RATE_HZ;

    printf("\r\n=== System Memory ===\r\n");
    printf("  App version       : %s\r\n", APP_VERSION);
    printf("  Uptime            : %lu s\r\n", (unsigned long)uptime_s);
    printf("  FreeRTOS heap free: %lu bytes\r\n",
           (unsigned long)xPortGetFreeHeapSize());
    printf("  Min heap ever free: %lu bytes\r\n",
           (unsigned long)xPortGetMinimumEverFreeHeapSize());
    printf("  Task count        : %lu\r\n",
           (unsigned long)uxTaskGetNumberOfTasks());
    printf("  LVGL display      : %dx%d\r\n",
           LV_PORT_DISP_HOR_RES, LV_PORT_DISP_VER_RES);
    printf("  LVGL buf lines    : %d x 2 buffers\r\n",
           LV_PORT_DISP_BUF_LINES);
    printf("=====================\r\n");
}

/* ======================================================================
 * 命令分发
 * ====================================================================== */
static void cmd_dispatch(const char *line)
{
    /* 跳过前导空格 */
    while (*line == ' ') line++;
    if (*line == '\0') return;

    char cmd[16];
    get_token(line, 0, cmd, sizeof(cmd));

    if (strcmp(cmd, "wifi") == 0)
        cmd_wifi(line);
    else if (strcmp(cmd, "city") == 0)
        cmd_city(line);
    else if (strcmp(cmd, "help") == 0)
        cmd_help();
    else if (strcmp(cmd, "mem") == 0)
        cmd_mem();
    else if (strcmp(cmd, "ota") == 0)
    {
        char url[200];
        if (get_token(line, 1, url, sizeof(url)))
            ota_run(url);
        else
            printf("Usage: ota <url>\r\n");
    }
    else
        printf("Unknown command: '%s'  (type 'help')\r\n", cmd);
}

/* ======================================================================
 * 命令处理任务（从队列里取行，分发处理）
 * ====================================================================== */
static void cmd_task(void *param)
{
    (void)param;
    char line[CMD_MAX_LEN];

    /* 开机打印一次提示 */
    vTaskDelay(pdMS_TO_TICKS(2000));
    printf("\r\n[CMD] ready. Type 'help' for commands.\r\n");

    while (1)
    {
        if (xQueueReceive(cmd_queue, line, portMAX_DELAY) == pdPASS)
        {
            printf("\r\n> %s\r\n", line);
            cmd_dispatch(line);
            printf("> ");
        }
    }
}

/* ======================================================================
 * 初始化入口
 * ====================================================================== */
void cmd_init(void)
{
    cmd_queue = xQueueCreate(CMD_QUEUE_DEPTH, CMD_MAX_LEN);
    configASSERT(cmd_queue);

    console_received_register(cmd_on_byte);

    xTaskCreate(cmd_task, "cmd", 512, NULL, 2, NULL);
}
