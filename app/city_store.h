#ifndef __CITY_STORE_H__
#define __CITY_STORE_H__

#include <stdbool.h>
#include <stdint.h>

/*
 * city_store.h -- 多城市配置管理
 *
 * 最多保存 5 个城市，PA0 短按循环切换，切换后立刻刷新天气。
 */

#define CITY_STORE_MAX      5
#define CITY_NAME_LEN       16   /* 显示名，如 "Wuhan"  */
#define CITY_LOCATION_LEN   24   /* Seniverse location，如 "wuhan" 或 "WT3Q0FW9ZJ3Q" */

typedef struct {
    char    name[CITY_NAME_LEN];
    char    location[CITY_LOCATION_LEN];
    uint8_t valid;
    uint8_t _pad[3];
} city_entry_t;

/* ==== 生命周期 ==== */
/* 开机调用；Flash 为空时自动写入 Wuhan/Beijing/Shanghai 三个默认城市 */
bool city_store_init(void);

/* ==== 查询 ==== */
int  city_store_count(void);
bool city_store_get(int index, city_entry_t *out);
int  city_store_current(void);           /* 当前显示的城市 index */
bool city_store_get_current(city_entry_t *out);

/* ==== 增删改 ==== */
bool city_store_add(const char *name, const char *location);
bool city_store_delete(int index);

/* ==== 业务 ==== */
/* 短按触发：切到下一个城市（循环），返回新的 index */
int  city_store_next(void);
bool city_store_set_current(int index);

#endif /* __CITY_STORE_H__ */
