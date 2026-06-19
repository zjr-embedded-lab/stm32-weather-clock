#ifndef __W25Q128_H__
#define __W25Q128_H__

#include <stdint.h>
#include <stdbool.h>

/*
 * w25q128.h -- W25Q128 SPI NOR Flash 驱动
 *
 * 硬件连接（来自原理图）：
 *   PB3  → SPI1_SCK   (W25Q128 CLK,  pin6)
 *   PB4  → SPI1_MISO  (W25Q128 DO,   pin2)
 *   PB5  → SPI1_MOSI  (W25Q128 DI,   pin5)
 *   PB14 → F_CS       (W25Q128 /CS,  pin1)  -- GPIO 软件控制
 *   WP(pin3)  → VCC3.3  写保护脚接高，始终允许写
 *   HOLD(pin7)→ VCC3.3  保持脚接高，不使用保持功能
 *
 * 容量：16MB（128Mbit）
 * 扇区：256 个 Block（64KB/Block），4096 个 Sector（4KB/Sector）
 * 页：   65536 页（256字节/页）
 *
 * 关键时序参数（来自 W25Q128 Datasheet）：
 *   最大 SPI 时钟：104MHz（我们用 APB2/2 = 42MHz，足够）
 *   扇区擦除时间：典型 45ms，最大 400ms
 *   页编程时间：  典型 0.4ms，最大 3ms
 */

/* ---- 容量常量 ---- */
#define W25Q128_FLASH_SIZE          (16 * 1024 * 1024)  /* 16MB */
#define W25Q128_SECTOR_SIZE         (4096)               /* 4KB */
#define W25Q128_PAGE_SIZE           (256)                /* 256B */
#define W25Q128_SECTOR_COUNT        (W25Q128_FLASH_SIZE / W25Q128_SECTOR_SIZE)

/* ---- 常用指令 ---- */
#define W25Q128_CMD_WRITE_ENABLE    0x06
#define W25Q128_CMD_WRITE_DISABLE   0x04
#define W25Q128_CMD_READ_STATUS1    0x05
#define W25Q128_CMD_READ_STATUS2    0x35
#define W25Q128_CMD_READ_DATA       0x03
#define W25Q128_CMD_PAGE_PROGRAM    0x02
#define W25Q128_CMD_SECTOR_ERASE    0x20    /* 4KB 扇区擦除 */
#define W25Q128_CMD_BLOCK_ERASE_32K 0x52
#define W25Q128_CMD_BLOCK_ERASE_64K 0xD8
#define W25Q128_CMD_CHIP_ERASE      0xC7
#define W25Q128_CMD_JEDEC_ID        0x9F
#define W25Q128_CMD_POWER_DOWN      0xB9
#define W25Q128_CMD_RELEASE_PD      0xAB

/* ---- 状态寄存器位 ---- */
#define W25Q128_STATUS_BUSY         (1 << 0)  /* 正在忙（擦/写） */
#define W25Q128_STATUS_WEL          (1 << 1)  /* 写使能锁存 */

/* ---- 期望的 JEDEC ID ---- */
#define W25Q128_JEDEC_MANUFACTURER  0xEF   /* Winbond */
#define W25Q128_JEDEC_DEVICE_ID     0x4018 /* W25Q128 */

/* ---- 公开接口 ---- */

/* 初始化 SPI1 和 CS 引脚，验证芯片 JEDEC ID，返回 false 表示芯片未响应 */
bool w25q128_init(void);

/* 读任意长度（跨页/扇区均可），addr+len 不得超过 16MB */
bool w25q128_read(uint32_t addr, void *buf, uint32_t len);

/* 写任意长度（内部自动按页拆分，不会自动擦除——写之前必须先 erase）*/
bool w25q128_write(uint32_t addr, const void *buf, uint32_t len);

/* 擦除一个 4KB 扇区（addr 必须是 4KB 对齐，即低 12 位为 0） */
bool w25q128_erase_sector(uint32_t addr);

/* 读取 JEDEC ID，用于自检 */
uint32_t w25q128_read_jedec_id(void);

/* \u81ea\u6d4b\uff1a\u7b2c\u4e00\u6b21\u70e7\u5f55\u540e\u5728 main_init \u91cc\u8c03\u7528\u4e00\u6b21\uff0c\u4e32\u53e3\u770b\u7ed3\u679c\uff0c\u786e\u8ba4\u9a71\u52a8\u6b63\u5e38 */
bool w25q128_self_test(void);

#endif /* __W25Q128_H__ */
