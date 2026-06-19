#include <stdint.h>
#include <string.h>
#include <stdio.h>
#include "stm32f4xx.h"
#include "ota_flag.h"

/*
 * bootloader.c -- 最小 OTA Bootloader
 *
 * 编译目标：0x08000000，大小 <= 32KB（Sector 0+1）
 * 功能：
 *   1. 检查 Sector 2 有无有效 OTA 标志
 *   2. 有 → 从 W25Q128 复制新固件到 0x08020000 → 验证 CRC → 清标志 → 跳转
 *   3. 没有 → 直接跳转到 0x08020000
 */

/* ======================================================================
 * 简单串口打印（不依赖 FreeRTOS，只用寄存器）
 * ====================================================================== */
/* File-scope CRC32 table and function (avoids ARMCC V5 local-static issues) */
static const uint32_t g_crc_tbl[16] = {
    0x00000000U, 0x1DB71064U, 0x3B6E20C8U, 0x26D930ACU,
    0x76DC4190U, 0x6B6B51F4U, 0x4DB26158U, 0x5005713CU,
    0xEDB88320U, 0xF00F9344U, 0xD6D6A3E8U, 0xCB61B38CU,
    0x9B64C2B0U, 0x86D3D2D4U, 0xA00AE278U, 0xBDBDF21CU,
};

static uint32_t crc32_buf(const uint8_t *data, uint32_t len)
{
    uint32_t crc = 0xFFFFFFFFU;
    for (uint32_t i = 0; i < len; i++)
    {
        crc ^= data[i];
        crc = (crc >> 4) ^ g_crc_tbl[crc & 0x0FU];
        crc = (crc >> 4) ^ g_crc_tbl[crc & 0x0FU];
    }
    return crc ^ 0xFFFFFFFFU;
}

static void uart_init(void)
{
    /* GPIOA9=TX, GPIOA10=RX, USART1, 115200 8N1 */
    RCC->AHB1ENR  |= RCC_AHB1ENR_GPIOAEN;
    RCC->APB2ENR  |= RCC_APB2ENR_USART1EN;

    /* PA9 AF7 */
    GPIOA->MODER  = (GPIOA->MODER  & ~(3U << 18)) | (2U << 18);
    GPIOA->AFR[1] = (GPIOA->AFR[1] & ~(0xFU << 4)) | (7U << 4);

    /* 115200 @ 168MHz APB2=84MHz  BRR = 84000000/115200 = 729.17 */
    USART1->BRR = 0x02D9;
    USART1->CR1 = USART_CR1_UE | USART_CR1_TE;
}

static void uart_putc(char c)
{
    while (!(USART1->SR & USART_SR_TXE));
    USART1->DR = (uint8_t)c;
}

static void uart_puts(const char *s)
{
    while (*s) uart_putc(*s++);
}

static void uart_put_hex(uint32_t v)
{
    uart_puts("0x");
    for (int i = 28; i >= 0; i -= 4)
    {
        uint8_t n = (v >> i) & 0xF;
        uart_putc(n < 10 ? '0' + n : 'A' + n - 10);
    }
}

/* ======================================================================
 * W25Q128 SPI 驱动（裸机版，不依赖 FreeRTOS）
 * ====================================================================== */
#define FLASH_CS_LOW()   GPIOB->BSRR = ((uint32_t)GPIO_Pin_14 << 16)  /* reset */
#define FLASH_CS_HIGH()  GPIOB->BSRR = GPIO_Pin_14                    /* set   */

static void spi1_init(void)
{
    RCC->AHB1ENR  |= RCC_AHB1ENR_GPIOBEN;
    RCC->APB2ENR  |= RCC_APB2ENR_SPI1EN;

    /* PB3=SCK PB4=MISO PB5=MOSI AF5 */
    GPIOB->MODER  = (GPIOB->MODER
                     & ~((3U<<6)|(3U<<8)|(3U<<10)))
                     |  ((2U<<6)|(2U<<8)|(2U<<10));
    GPIOB->AFR[0] = (GPIOB->AFR[0]
                     & ~((0xFU<<12)|(0xFU<<16)|(0xFU<<20)))
                     |  ((5U<<12)|(5U<<16)|(5U<<20));

    /* PB14 = CS, output high */
    GPIOB->MODER  = (GPIOB->MODER & ~(3U<<28)) | (1U<<28);
    GPIOB->OSPEEDR|= (3U<<28);
    FLASH_CS_HIGH();

    /* SPI1: Master, Mode0, 8bit, APB2/4=21MHz */
    SPI1->CR1 = SPI_CR1_MSTR | SPI_CR1_SSM | SPI_CR1_SSI
              | SPI_CR1_BR_0   /* /4 */
              | SPI_CR1_SPE;

    /* Flush RX */
    while (SPI1->SR & SPI_SR_RXNE) (void)SPI1->DR;
}

static uint8_t spi1_byte(uint8_t tx)
{
    while (!(SPI1->SR & SPI_SR_TXE));
    SPI1->DR = tx;
    while (!(SPI1->SR & SPI_SR_RXNE));
    return (uint8_t)SPI1->DR;
}

static void flash_read(uint32_t addr, void *buf, uint32_t len)
{
    FLASH_CS_LOW();
    spi1_byte(0x03);
    spi1_byte((addr >> 16) & 0xFF);
    spi1_byte((addr >>  8) & 0xFF);
    spi1_byte( addr        & 0xFF);
    uint8_t *p = (uint8_t *)buf;
    for (uint32_t i = 0; i < len; i++)
        p[i] = spi1_byte(0xFF);
    FLASH_CS_HIGH();
}

/* ======================================================================
 * 内部 Flash 编程（裸机）
 * ====================================================================== */

/* 扇区号 → 擦除命令 SNB 字段 */
static uint8_t sector_of(uint32_t addr)
{
    if (addr < 0x08004000) return 0;
    if (addr < 0x08008000) return 1;
    if (addr < 0x0800C000) return 2;
    if (addr < 0x08010000) return 3;
    if (addr < 0x08020000) return 4;
    if (addr < 0x08040000) return 5;
    if (addr < 0x08060000) return 6;
    if (addr < 0x08080000) return 7;
    if (addr < 0x080A0000) return 8;
    if (addr < 0x080C0000) return 9;
    if (addr < 0x080E0000) return 10;
    return 11;
}

static void flash_unlock(void)
{
    FLASH->KEYR = 0x45670123U;
    FLASH->KEYR = 0xCDEF89ABU;
}

static void flash_lock(void)
{
    FLASH->CR |= FLASH_CR_LOCK;
}

static void flash_wait_busy(void)
{
    while (FLASH->SR & FLASH_SR_BSY);
}

static void iflash_erase_sector(uint8_t sector)
{
    flash_wait_busy();
    FLASH->CR &= ~FLASH_CR_SNB;
    FLASH->CR |= FLASH_CR_SER | ((uint32_t)sector << 3);
    FLASH->CR |= FLASH_CR_STRT;
    flash_wait_busy();
    FLASH->CR &= ~FLASH_CR_SER;
}

/* 按字写入（内部 Flash 每次必须写完整字宽） */
static void iflash_write_word(uint32_t addr, uint32_t data)
{
    flash_wait_busy();
    FLASH->CR &= ~FLASH_CR_PSIZE;
    FLASH->CR |= FLASH_CR_PSIZE_1 | FLASH_CR_PG;  /* x32 */
    *(volatile uint32_t *)addr = data;
    flash_wait_busy();
    FLASH->CR &= ~FLASH_CR_PG;
}

/* 擦除 App 区（Sector 5-7 for VETx 512KB），然后逐字写入 */
/* 清除 OTA 标志（擦除 Sector 2） */
static void clear_ota_flag(void)
{
    iflash_erase_sector(sector_of(OTA_FLAG_ADDR));
    uart_puts("[BL] OTA flag cleared\r\n");
}

/* ======================================================================
 * CRC32
 * ====================================================================== */
/* ======================================================================
 * 跳转到 App
 * ====================================================================== */
typedef void (*app_func_t)(void);

static void jump_to_app(void)
{
    uint32_t *app_vectors = (uint32_t *)OTA_APP_ADDR;

    /* 检查栈指针是否在合理范围（SRAM：0x20000000~0x20020000） */
    uint32_t sp = app_vectors[0];
    if (sp < 0x20000000U || sp > 0x20020000U)
    {
        uart_puts("[BL] no valid App at ");
        uart_put_hex(OTA_APP_ADDR);
        uart_puts(", halting\r\n");
        while (1);
    }

    uart_puts("[BL] jumping to App...\r\n");
    while ((USART1->SR & USART_SR_TXE) == 0);  /* flush */

    /* 关中断，重定向向量表 */
    __disable_irq();
    SCB->VTOR = OTA_APP_ADDR;

    /* 设置主栈指针 */
    __set_MSP(sp);

    /* 取 Reset_Handler 地址并跳转 */
    app_func_t reset_handler = (app_func_t)app_vectors[1];
    reset_handler();
}

/* ======================================================================
 * Bootloader 入口（在 startup 里调用）
 * ====================================================================== */
void bootloader_main(void)
{
    uart_init();
    uart_puts("\r\n[BL] WeatherClock Bootloader v1.0\r\n");

    /* 读取 OTA 标志 */
    ota_flag_t flag;
    memcpy(&flag, (void *)OTA_FLAG_ADDR, sizeof(flag));

    if (flag.magic != OTA_FLAG_MAGIC)
    {
        uart_puts("[BL] no OTA flag, jumping to App\r\n");
        jump_to_app();
        return;
    }

    /* 有 OTA 标志 */
    uart_puts("[BL] OTA flag found! fw_size=");
    uart_put_hex(flag.fw_size);
    uart_puts(" crc=");
    uart_put_hex(flag.fw_crc32);
    uart_puts("\r\n");

    /* 检查固件大小合理性 */
    if (flag.fw_size == 0 || flag.fw_size > OTA_APP_MAX_SIZE)
    {
        uart_puts("[BL] invalid fw_size, skipping OTA\r\n");
        clear_ota_flag();
        jump_to_app();
        return;
    }

    /* 初始化 SPI Flash */
    spi1_init();
    uart_puts("[BL] reading firmware from W25Q128...\r\n");

    /* 从 W25Q128 读固件到 RAM（用 SRAM 末尾区域作为临时缓冲） */
    /* STM32F407VETx SRAM: 0x20000000 ~ 0x2001FFFF (128KB)
     * App ZI-data 大概占 112KB，从 0x20000000 开始
     * 使用 0x2001C000 开始的最后 16KB 作为按页中转缓冲 */
#define PAGE_BUF_ADDR  0x2001C000U
#define PAGE_SIZE      4096U

    /* 先验证 CRC（边读边算，不需要整块读入 RAM） */
    uart_puts("[BL] verifying CRC...\r\n");
    uint8_t *page_buf = (uint8_t *)PAGE_BUF_ADDR;

    /* CRC self-test: crc32_buf({Hello}) == 0xF7D18982 */
    {
        static const uint8_t hello[5] = {0x48,0x65,0x6C,0x6C,0x6F};
        uint32_t st = crc32_buf(hello, 5);
        uart_puts("[BL] CRC self-test: "); uart_put_hex(st);
        uart_puts(" (expect 0xF7D18982)\r\n");
    }

    /* Print first 4 bytes from flash for cross-check with .bin */
    flash_read(OTA_FW_ADDR, page_buf, 4);
    uart_puts("[BL] flash[0..3]: ");
    uart_put_hex(page_buf[0]); uart_puts(" ");
    uart_put_hex(page_buf[1]); uart_puts(" ");
    uart_put_hex(page_buf[2]); uart_puts(" ");
    uart_put_hex(page_buf[3]); uart_puts("\r\n");

    /* Compute CRC using global function */
    uint32_t crc_calc = 0xFFFFFFFFU;
    for (uint32_t offset = 0; offset < flag.fw_size; offset += PAGE_SIZE)
    {
        uint32_t chunk = PAGE_SIZE;
        if (offset + chunk > flag.fw_size)
            chunk = flag.fw_size - offset;
        flash_read(OTA_FW_ADDR + offset, page_buf, chunk);
        for (uint32_t i = 0; i < chunk; i++)
        {
            crc_calc ^= page_buf[i];
            crc_calc = (crc_calc >> 4) ^ g_crc_tbl[crc_calc & 0x0FU];
            crc_calc = (crc_calc >> 4) ^ g_crc_tbl[crc_calc & 0x0FU];
        }
    }
    crc_calc ^= 0xFFFFFFFFU;

    if (crc_calc != flag.fw_crc32)
    {
        uart_puts("[BL] CRC mismatch: calc=");
        uart_put_hex(crc_calc);
        uart_puts(" stored=");
        uart_put_hex(flag.fw_crc32);
        uart_puts("\r\n[BL] OTA aborted, jumping to old App\r\n");
        clear_ota_flag();
        jump_to_app();
        return;
    }
    uart_puts("[BL] CRC OK\r\n");

    /* 解锁内部 Flash，烧写新固件 */
    flash_unlock();

    /* 逐页读出并写入 */
    bool ok = true;
    for (uint32_t offset = 0; offset < flag.fw_size; offset += PAGE_SIZE)
    {
        uint32_t chunk = PAGE_SIZE;
        if (offset + chunk > flag.fw_size)
            chunk = flag.fw_size - offset;
        flash_read(OTA_FW_ADDR + offset, page_buf, chunk);

        /* 第一次进入时擦除所需扇区（iflash_program_app 内部处理） */
        if (offset == 0)
        {
            /* 擦除 App 扇区 */
            uint32_t end_addr = OTA_APP_ADDR + flag.fw_size;
            uint8_t  fs = sector_of(OTA_APP_ADDR);
            uint8_t  ls = sector_of(end_addr - 1);
            uart_puts("[BL] erasing App sectors...\r\n");
            for (uint8_t s = fs; s <= ls; s++)
                iflash_erase_sector(s);
            uart_puts("[BL] programming...\r\n");
        }

        /* 逐字写入 */
        uint32_t words = (chunk + 3) / 4;
        for (uint32_t i = 0; i < words; i++)
        {
            uint32_t word = 0;
            uint32_t bytes = (i * 4 + 4 <= chunk) ? 4 : (chunk - i * 4);
            memcpy(&word, page_buf + i * 4, bytes);
            iflash_write_word(OTA_APP_ADDR + offset + i * 4, word);
        }

        /* 进度 */
    }

    flash_lock();

    /* 验证 */
    uart_puts("[BL] verifying...\r\n");
    for (uint32_t offset = 0; offset < flag.fw_size && ok; offset += PAGE_SIZE)
    {
        uint32_t chunk = PAGE_SIZE;
        if (offset + chunk > flag.fw_size) chunk = flag.fw_size - offset;
        flash_read(OTA_FW_ADDR + offset, page_buf, chunk);
        if (memcmp((void *)(OTA_APP_ADDR + offset), page_buf, chunk) != 0)
        {
            uart_puts("[BL] verify FAIL at ");
            uart_put_hex(OTA_APP_ADDR + offset);
            uart_puts("\r\n");
            ok = false;
        }
    }

    if (ok)
    {
        uart_puts("[BL] OTA success! clearing flag...\r\n");
        clear_ota_flag();
        uart_puts("[BL] jumping to new App\r\n");
    }
    else
    {
        uart_puts("[BL] OTA failed, clearing flag, jumping to old App\r\n");
        clear_ota_flag();
    }

    jump_to_app();
}
