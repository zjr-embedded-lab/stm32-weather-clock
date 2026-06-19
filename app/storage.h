#ifndef __STORAGE_H__
#define __STORAGE_H__

/*
 * storage.h -- 持久化存储抽象层
 *
 * 职责：
 *   1. 统一管理 W25Q128 的分区地址
 *   2. 提供带 CRC32 校验的结构体读写接口
 *   3. 屏蔽 Flash 的"先擦再写"细节
 *
 * 上层（wifi_store / city_store）只需调用：
 *   storage_load()  -- 读出并校验
 *   storage_save()  -- 擦除扇区再写入
 * 不需要关心 Flash 底层操作。
 */

#include <stdbool.h>
#include <stdint.h>

/* ====== 分区地址（每个分区占一个 4KB 扇区） ====== */
#define STORAGE_ADDR_WIFI       0x000000U   /* WiFi 配置区   4KB */
#define STORAGE_ADDR_CITY       0x001000U   /* 城市配置区    4KB */
#define STORAGE_ADDR_SYS        0x002000U   /* 系统配置预留  4KB */
#define STORAGE_ADDR_HISTORY    0x003000U   /* 历史数据      52KB */
/* 0x010000 以后预留字库 / OTA */

/* ====== 公开接口 ====== */

/* 初始化底层 Flash 驱动，返回 false 表示硬件异常 */
bool storage_init(void);

/*
 * 从指定扇区读出数据并验证 CRC32
 *   addr : 分区地址（4KB 对齐）
 *   buf  : 接收缓冲
 *   size : 数据大小（不含 CRC 字段）
 * 返回 false：读取失败 或 CRC 校验不通过
 */
bool storage_load(uint32_t addr, void *buf, uint32_t size);

/*
 * 将数据写入指定扇区（先擦再写）
 *   addr : 分区地址（4KB 对齐）
 *   buf  : 待写数据
 *   size : 数据大小（不含 CRC 字段）
 * 返回 false：擦除或写入失败
 */
bool storage_save(uint32_t addr, const void *buf, uint32_t size);

/* CRC32 计算（IEEE 802.3），供外部验证使用 */
uint32_t storage_crc32(const void *data, uint32_t len);

#endif /* __STORAGE_H__ */
