#include <stdio.h>
#include <string.h>
#include "wifi_store.h"
#include "storage.h"
#include "esp_at.h"

/*
 * wifi_store.c -- 多 WiFi 配置管理
 *
 * 设计原则：
 *   - 所有数据在 RAM 里维护一份缓存（g_store），读取不访问 Flash
 *   - 增删改后调用 flush() 一次性写入 Flash
 *   - 开机 wifi_store_init() 从 Flash 加载，Flash 为空则写入默认值
 */

/* ====== 内部存储结构 ====== */
typedef struct {
    uint8_t      count;                    /* 有效条目数 0~5 */
    uint8_t      current;                  /* 上次成功连接的 index */
    uint8_t      _pad[2];
    wifi_entry_t entries[WIFI_STORE_MAX];
} wifi_store_data_t;

static wifi_store_data_t g_store;

/* ====== 内部工具 ====== */

static bool flush(void)
{
    return storage_save(STORAGE_ADDR_WIFI, &g_store, sizeof(g_store));
}

static void rebuild_count(void)
{
    int n = 0;
    for (int i = 0; i < WIFI_STORE_MAX; i++)
        if (g_store.entries[i].valid)
            n++;
    g_store.count = (uint8_t)n;
}

/* ====== 公开接口 ====== */

bool wifi_store_init(void)
{
    memset(&g_store, 0, sizeof(g_store));

    if (storage_load(STORAGE_ADDR_WIFI, &g_store, sizeof(g_store)))
    {
        /* Flash 有效，重建 count 防止不一致 */
        rebuild_count();
        printf("[WIFI_STORE] loaded %d WiFi(s), last=%d\n",
               g_store.count, g_store.current);
            return true;
    }

    /* Flash 为空或损坏，用默认值初始化 */
    printf("[WIFI_STORE] no saved config, starting fresh\n");
    g_store.count   = 0;
    g_store.current = 0;
    /* 不写 Flash，等第一次 add 时再写，避免不必要的擦除 */
    return true;
}

int wifi_store_count(void)
{
    return g_store.count;
}

bool wifi_store_get(int index, wifi_entry_t *out)
{
    if (out == NULL || index < 0 || index >= WIFI_STORE_MAX)
        return false;
    if (!g_store.entries[index].valid)
        return false;
    memcpy(out, &g_store.entries[index], sizeof(wifi_entry_t));
    return true;
}

int wifi_store_find(const char *ssid)
{
    if (ssid == NULL) return -1;
    for (int i = 0; i < WIFI_STORE_MAX; i++)
    {
        if (g_store.entries[i].valid &&
            strncmp(g_store.entries[i].ssid, ssid, WIFI_SSID_LEN) == 0)
            return i;
    }
    return -1;
}

bool wifi_store_add(const char *ssid, const char *password)
{
    if (ssid == NULL || password == NULL) return false;
    if (strlen(ssid)     >= WIFI_SSID_LEN)     return false;
    if (strlen(password) >= WIFI_PASSWORD_LEN) return false;

    /* 已存在则更新密码 */
    int idx = wifi_store_find(ssid);
    if (idx >= 0)
    {
        strncpy(g_store.entries[idx].password, password, WIFI_PASSWORD_LEN - 1);
        g_store.entries[idx].password[WIFI_PASSWORD_LEN - 1] = '\0';
        printf("[WIFI_STORE] updated: %s\n", ssid);
        return flush();
    }

    /* 找一个空槽 */
    int slot = -1;
    for (int i = 0; i < WIFI_STORE_MAX; i++)
    {
        if (!g_store.entries[i].valid) { slot = i; break; }
    }

    if (slot < 0)
    {
        printf("[WIFI_STORE] full (max %d), delete one first\n", WIFI_STORE_MAX);
        return false;
    }

    memset(&g_store.entries[slot], 0, sizeof(wifi_entry_t));
    strncpy(g_store.entries[slot].ssid,     ssid,     WIFI_SSID_LEN - 1);
    strncpy(g_store.entries[slot].password, password, WIFI_PASSWORD_LEN - 1);
    g_store.entries[slot].valid = 1;
    rebuild_count();

    printf("[WIFI_STORE] added [%d]: %s (total %d)\n", slot, ssid, g_store.count);
    return flush();
}

bool wifi_store_delete(int index)
{
    if (index < 0 || index >= WIFI_STORE_MAX)       return false;
    if (!g_store.entries[index].valid)               return false;

    printf("[WIFI_STORE] deleted [%d]: %s\n", index, g_store.entries[index].ssid);
    memset(&g_store.entries[index], 0, sizeof(wifi_entry_t));
    rebuild_count();

    /* 如果删的是 current，重置为第一个有效条目 */
    if (g_store.current == (uint8_t)index)
    {
        g_store.current = 0;
        for (int i = 0; i < WIFI_STORE_MAX; i++)
        {
            if (g_store.entries[i].valid) { g_store.current = (uint8_t)i; break; }
        }
    }
    return flush();
}

bool wifi_store_clear_all(void)
{
    memset(&g_store, 0, sizeof(g_store));
    printf("[WIFI_STORE] cleared all\n");
    return flush();
}

int wifi_store_pick_best(void)
{
    if (g_store.count == 0) return -1;

    /* 只有一个已保存，直接返回，省去扫描时间 */
    if (g_store.count == 1)
    {
        for (int i = 0; i < WIFI_STORE_MAX; i++)
            if (g_store.entries[i].valid) return i;
    }

    /* 扫描周边 AP */
    printf("[WIFI_STORE] scanning APs...\n");
    esp_ap_info_t ap_list[ESP_SCAN_MAX];
    int ap_count = esp_at_scan_wifi(ap_list, ESP_SCAN_MAX);

    if (ap_count <= 0)
    {
        printf("[WIFI_STORE] scan failed, fallback to last used [%d]\n", g_store.current);
        /* 扫描失败退回上次用的那个 */
        if (g_store.entries[g_store.current].valid)
            return g_store.current;
        /* current 无效则找第一个有效的 */
        for (int i = 0; i < WIFI_STORE_MAX; i++)
            if (g_store.entries[i].valid) return i;
        return -1;
    }

    /* 在扫描结果里，找与已保存列表匹配的、RSSI 最强的 */
    int  best_index = -1;
    int  best_rssi  = -999;

    for (int a = 0; a < ap_count; a++)
    {
        int saved_idx = wifi_store_find(ap_list[a].ssid);
        if (saved_idx < 0) continue;   /* 不在已保存列表里 */

        if (ap_list[a].rssi > best_rssi)
        {
            best_rssi  = ap_list[a].rssi;
            best_index = saved_idx;
        }
    }

    if (best_index >= 0)
        printf("[WIFI_STORE] best: [%d] %s (RSSI=%d)\n",
               best_index, g_store.entries[best_index].ssid, best_rssi);
    else
        printf("[WIFI_STORE] no saved AP in range\n");

    return best_index;
}

/* 记录本次成功连接的 index，下次开机直接先试这个 */
void wifi_store_set_current(int index)
{
    if (index < 0 || index >= WIFI_STORE_MAX) return;
    if (g_store.current == (uint8_t)index)    return;
    g_store.current = (uint8_t)index;
    flush();
}

int wifi_store_get_current(void)
{
    return (int)g_store.current;
}
