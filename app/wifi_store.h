#ifndef __WIFI_STORE_H__
#define __WIFI_STORE_H__

#include <stdbool.h>
#include <stdint.h>

/*
 * wifi_store.h —— 多 WiFi 配置管理
 *
 * 最多保存 5 个 WiFi 凭据，持久化到 W25Q64。
 * 开机扫描周边 AP，在已保存列表中找信号最强的去连。
 *
 * 存储结构（写入 W25Q64 WIFI 分区）：
 *
 *   +-------------------+ offset 0
 *   | magic   (4B)      |  = 0xA5A55A5A
 *   | count   (1B)      |  有效条目数 0~5
 *   | current (1B)      |  上次使用的条目 index（开机优先尝试）
 *   | reserved(2B)      |
 *   +-------------------+ offset 8
 *   | entry[0] (104B)   |  ssid(33) + pwd(65) + flag(1) + crc(4) + pad(1)
 *   | entry[1] (104B)   |
 *   | entry[2] (104B)   |
 *   | entry[3] (104B)   |
 *   | entry[4] (104B)   |
 *   +-------------------+
 *   总共 8 + 5*104 = 528 字节，在 4KB 扇区里宽裕
 */

#define WIFI_STORE_MAX          5
#define WIFI_SSID_LEN           33
#define WIFI_PASSWORD_LEN       65

typedef struct {
    char    ssid[WIFI_SSID_LEN];
    char    password[WIFI_PASSWORD_LEN];
    uint8_t valid;          /* 1=有效, 0=已删除 */
    uint8_t _pad[1];
    uint32_t crc32;         /* 对前面字段的校验 */
} wifi_entry_t;

/* ==== 生命周期 ==== */
bool wifi_store_init(void);          /* 开机调用，加载 Flash 内容到 RAM */

/* ==== 查询 ==== */
int  wifi_store_count(void);                         /* 当前有效条目数 */
bool wifi_store_get(int index, wifi_entry_t *out);   /* 读取第 N 条 */
int  wifi_store_find(const char *ssid);              /* 按 SSID 查找，返回 index 或 -1 */

/* ==== 增删改 ==== */
bool wifi_store_add(const char *ssid, const char *password);  /* 已存在则更新密码 */
bool wifi_store_delete(int index);
bool wifi_store_clear_all(void);

/* ==== 业务 ==== */
/* 扫描周边 AP，返回已保存列表中信号最强的 index；没匹配到返回 -1 */
int  wifi_store_pick_best(void);


/* ==== 连接历史 ==== */
void wifi_store_set_current(int index);  /* 连接成功后调用，下次开机优先试这个 */
int  wifi_store_get_current(void);
#endif /* __WIFI_STORE_H__ */
