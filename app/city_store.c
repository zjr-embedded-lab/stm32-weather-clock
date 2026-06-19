#include <stdio.h>
#include <string.h>
#include "city_store.h"
#include "storage.h"

/*
 * city_store.c -- 多城市配置管理
 *
 * 结构与 wifi_store 完全对称：
 *   - RAM 缓存 g_store，读取不访问 Flash
 *   - 增删改后 flush() 写 Flash
 *   - 开机 city_store_init() 加载，为空则写入三个默认城市
 */

typedef struct {
    uint8_t      count;
    uint8_t      current;   /* 当前显示的城市 index */
    uint8_t      _pad[2];
    city_entry_t entries[CITY_STORE_MAX];
} city_store_data_t;

static city_store_data_t g_store;

/* 默认城市：首次烧录自动写入 */
static const city_entry_t default_cities[] = {
    { "武汉",    "wuhan",    1, {0} },
    { "北京",  "beijing",  1, {0} },
    { "上海", "shanghai", 1, {0} },
};
#define DEFAULT_CITY_COUNT  (int)(sizeof(default_cities) / sizeof(default_cities[0]))

/* ====== 内部工具 ====== */

static bool flush(void)
{
    return storage_save(STORAGE_ADDR_CITY, &g_store, sizeof(g_store));
}

static void rebuild_count(void)
{
    int n = 0;
    for (int i = 0; i < CITY_STORE_MAX; i++)
        if (g_store.entries[i].valid) n++;
    g_store.count = (uint8_t)n;
}

/* ====== 公开接口 ====== */

bool city_store_init(void)
{
    memset(&g_store, 0, sizeof(g_store));

    if (storage_load(STORAGE_ADDR_CITY, &g_store, sizeof(g_store)))
    {
        rebuild_count();
        printf("[CITY_STORE] loaded %d city(s), current=%d (%s)\n",
               g_store.count,
               g_store.current,
               g_store.entries[g_store.current].name);
        return true;
    }

    /* Flash 为空，写入默认城市 */
    printf("[CITY_STORE] no saved config, writing defaults...\n");
    for (int i = 0; i < DEFAULT_CITY_COUNT; i++)
        g_store.entries[i] = default_cities[i];
    g_store.count   = (uint8_t)DEFAULT_CITY_COUNT;
    g_store.current = 0;

    if (!flush())
    {
        printf("[CITY_STORE] init flush failed\n");
        return false;
    }
    printf("[CITY_STORE] defaults written: Wuhan / Beijing / Shanghai\n");
    return true;
}

int city_store_count(void)
{
    return (int)g_store.count;
}

bool city_store_get(int index, city_entry_t *out)
{
    if (out == NULL || index < 0 || index >= CITY_STORE_MAX) return false;
    if (!g_store.entries[index].valid)                        return false;
    memcpy(out, &g_store.entries[index], sizeof(city_entry_t));
    return true;
}

int city_store_current(void)
{
    return (int)g_store.current;
}

bool city_store_get_current(city_entry_t *out)
{
    return city_store_get((int)g_store.current, out);
}

bool city_store_add(const char *name, const char *location)
{
    if (name == NULL || location == NULL)          return false;
    if (strlen(name)     >= CITY_NAME_LEN)         return false;
    if (strlen(location) >= CITY_LOCATION_LEN)     return false;

    /* 已存在（按 location 判断）则更新 name */
    for (int i = 0; i < CITY_STORE_MAX; i++)
    {
        if (g_store.entries[i].valid &&
            strncmp(g_store.entries[i].location, location, CITY_LOCATION_LEN) == 0)
        {
            strncpy(g_store.entries[i].name, name, CITY_NAME_LEN - 1);
            printf("[CITY_STORE] updated [%d]: %s\n", i, name);
            return flush();
        }
    }

    /* 找空槽 */
    int slot = -1;
    for (int i = 0; i < CITY_STORE_MAX; i++)
        if (!g_store.entries[i].valid) { slot = i; break; }

    if (slot < 0)
    {
        printf("[CITY_STORE] full (max %d)\n", CITY_STORE_MAX);
        return false;
    }

    memset(&g_store.entries[slot], 0, sizeof(city_entry_t));
    strncpy(g_store.entries[slot].name,     name,     CITY_NAME_LEN - 1);
    strncpy(g_store.entries[slot].location, location, CITY_LOCATION_LEN - 1);
    g_store.entries[slot].valid = 1;
    rebuild_count();

    printf("[CITY_STORE] added [%d]: %s / %s (total %d)\n",
           slot, name, location, g_store.count);
    return flush();
}

bool city_store_delete(int index)
{
    if (index < 0 || index >= CITY_STORE_MAX)  return false;
    if (!g_store.entries[index].valid)          return false;
    if (g_store.count <= 1)
    {
        printf("[CITY_STORE] cannot delete last city\n");
        return false;
    }

    printf("[CITY_STORE] deleted [%d]: %s\n", index, g_store.entries[index].name);
    memset(&g_store.entries[index], 0, sizeof(city_entry_t));
    rebuild_count();

    /* 如果删的是当前显示城市，切到第一个有效的 */
    if (g_store.current == (uint8_t)index)
    {
        for (int i = 0; i < CITY_STORE_MAX; i++)
        {
            if (g_store.entries[i].valid)
            {
                g_store.current = (uint8_t)i;
                break;
            }
        }
    }
    return flush();
}

bool city_store_set_current(int index)
{
    if (index < 0 || index >= CITY_STORE_MAX)  return false;
    if (!g_store.entries[index].valid)          return false;
    if (g_store.current == (uint8_t)index)      return true;

    g_store.current = (uint8_t)index;
    return flush();
}

int city_store_next(void)
{
    if (g_store.count == 0) return -1;

    /* 从当前位置往后找下一个有效条目，循环一圈 */
    int start = (int)g_store.current;
    for (int i = 1; i <= CITY_STORE_MAX; i++)
    {
        int idx = (start + i) % CITY_STORE_MAX;
        if (g_store.entries[idx].valid)
        {
            g_store.current = (uint8_t)idx;
            flush();
            printf("[CITY_STORE] switched to [%d]: %s\n",
                   idx, g_store.entries[idx].name);
            return idx;
        }
    }
    return (int)g_store.current;  /* 只有一个城市，不切换 */
}
