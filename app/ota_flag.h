#ifndef __OTA_FLAG_H__
#define __OTA_FLAG_H__

#include <stdint.h>
#include <stdbool.h>

/*
 * ota_flag.h -- OTA 标志区定义，App 和 Bootloader 共享
 *
 * 存储位置：内部 Flash Sector 2（0x08008000，16KB）
 *
 * STM32F407VETx（512KB）扇区划分：
 *   Sector 0: 0x08000000  16KB  Bootloader
 *   Sector 1: 0x08004000  16KB  Bootloader
 *   Sector 2: 0x08008000  16KB  OTA 标志区   ← 这里
 *   Sector 3: 0x0800C000  16KB  保留
 *   Sector 4: 0x08010000  64KB  保留
 *   Sector 5: 0x08020000  128KB App 起始     ← App 从这里
 *   Sector 6: 0x08040000  128KB App
 *   Sector 7: 0x08060000  128KB App
 *   Sector 8: 0x08080000  128KB App（STM32F407VETx 到这里结束，共 512KB）
 *
 * W25Q128 固件暂存区：0x100000（1MB，够放一个完整 App）
 */

/* 标志区在内部 Flash 的地址 */
#define OTA_FLAG_ADDR       0x08008000U

/* W25Q128 里新固件的起始地址 */
#define OTA_FW_ADDR         0x100000U

/* App 在内部 Flash 的起始地址 */
#define OTA_APP_ADDR        0x08020000U

/* App 最大大小（3 个 sector = 128+128+128 = 384KB） */
#define OTA_APP_MAX_SIZE    (896 * 1024U)

/* 魔数，用于快速判断标志是否有效 */
#define OTA_FLAG_MAGIC      0xA55AA55AU

/* OTA 标志结构体（写入内部 Flash Sector 2） */
typedef struct {
    uint32_t magic;         /* OTA_FLAG_MAGIC */
    uint32_t fw_size;       /* 新固件的字节数 */
    uint32_t fw_crc32;      /* 新固件的 CRC32 校验值 */
    uint32_t reserved;
} ota_flag_t;

#endif /* __OTA_FLAG_H__ */
