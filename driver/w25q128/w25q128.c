#include <string.h>
#include <stdio.h>
#include "stm32f4xx.h"
#include "FreeRTOS.h"
#include "task.h"
#include "w25q128.h"


#define FLASH_CS_LOW()   GPIO_ResetBits(GPIOB, GPIO_Pin_14)
#define FLASH_CS_HIGH()  GPIO_SetBits(GPIOB,   GPIO_Pin_14)

static void spi1_gpio_init(void)
{
    
    RCC_AHB1PeriphClockCmd(RCC_AHB1Periph_GPIOB, ENABLE);

    
    GPIO_PinAFConfig(GPIOB, GPIO_PinSource3, GPIO_AF_SPI1);
    GPIO_PinAFConfig(GPIOB, GPIO_PinSource4, GPIO_AF_SPI1);
    GPIO_PinAFConfig(GPIOB, GPIO_PinSource5, GPIO_AF_SPI1);

    GPIO_InitTypeDef GPIO_InitStruct;
    GPIO_StructInit(&GPIO_InitStruct);
    GPIO_InitStruct.GPIO_Mode  = GPIO_Mode_AF;
    GPIO_InitStruct.GPIO_Speed = GPIO_High_Speed;
    GPIO_InitStruct.GPIO_OType = GPIO_OType_PP;
    GPIO_InitStruct.GPIO_PuPd  = GPIO_PuPd_NOPULL;
    GPIO_InitStruct.GPIO_Pin   = GPIO_Pin_3 | GPIO_Pin_4 | GPIO_Pin_5;
    GPIO_Init(GPIOB, &GPIO_InitStruct);

    
    GPIO_InitStruct.GPIO_Mode  = GPIO_Mode_OUT;
    GPIO_InitStruct.GPIO_OType = GPIO_OType_PP;
    GPIO_InitStruct.GPIO_PuPd  = GPIO_PuPd_UP;
    GPIO_InitStruct.GPIO_Speed = GPIO_High_Speed;
    GPIO_InitStruct.GPIO_Pin   = GPIO_Pin_14;
    GPIO_Init(GPIOB, &GPIO_InitStruct);
    FLASH_CS_HIGH();
}

static void spi1_peripheral_init(void)
{
    
    SPI_InitTypeDef SPI_InitStruct;
    SPI_StructInit(&SPI_InitStruct);
    SPI_InitStruct.SPI_Direction         = SPI_Direction_2Lines_FullDuplex;
    SPI_InitStruct.SPI_Mode              = SPI_Mode_Master;
    SPI_InitStruct.SPI_DataSize          = SPI_DataSize_8b;
    SPI_InitStruct.SPI_CPOL              = SPI_CPOL_Low;
    SPI_InitStruct.SPI_CPHA              = SPI_CPHA_1Edge;
    SPI_InitStruct.SPI_NSS               = SPI_NSS_Soft;
    SPI_InitStruct.SPI_BaudRatePrescaler = SPI_BaudRatePrescaler_4; /* 84/4=21MHz */
    SPI_InitStruct.SPI_FirstBit          = SPI_FirstBit_MSB;
    SPI_Init(SPI1, &SPI_InitStruct);
    SPI_Cmd(SPI1, ENABLE);

    /* Flush RX FIFO: SPI enable may leave stale data that causes
     * the first JEDEC read to return 0xFFFFFF. */
    while (SPI_GetFlagStatus(SPI1, SPI_FLAG_RXNE) == SET)
        (void)SPI_ReceiveData(SPI1);
}


static uint8_t spi1_transfer_byte(uint8_t tx)
{
    while (SPI_GetFlagStatus(SPI1, SPI_FLAG_TXE) == RESET);
    SPI_SendData(SPI1, tx);
    while (SPI_GetFlagStatus(SPI1, SPI_FLAG_RXNE) == RESET);
    return (uint8_t)SPI_ReceiveData(SPI1);
}


static bool wait_not_busy(uint32_t timeout_ms)
{
    for (uint32_t i = 0; i < timeout_ms * 10; i++)
    {
        FLASH_CS_LOW();
        spi1_transfer_byte(W25Q128_CMD_READ_STATUS1);
        uint8_t status = spi1_transfer_byte(0xFF);
        FLASH_CS_HIGH();

        if ((status & W25Q128_STATUS_BUSY) == 0)
            return true;

        vTaskDelay(pdMS_TO_TICKS(1));
    }
    printf("[W25Q128] wait_not_busy timeout!\n");
    return false;
}

static void write_enable(void)
{
    FLASH_CS_LOW();
    spi1_transfer_byte(W25Q128_CMD_WRITE_ENABLE);
    FLASH_CS_HIGH();
}



bool w25q128_init(void)
{
    
    RCC_APB2PeriphClockCmd(RCC_APB2Periph_SPI1, ENABLE);

    spi1_gpio_init();
    spi1_peripheral_init();

    /* SPI RX FIFO flush: after SPI init, the RX buffer may have a stale byte.
     * Without flushing, the first JEDEC read is off by one and returns 0xFFFFFF. */
    while (SPI_GetFlagStatus(SPI1, SPI_FLAG_RXNE) == SET)
        (void)SPI_ReceiveData(SPI1);

    /* One dummy transfer to fully stabilize SPI state machine */
    FLASH_CS_LOW();
    spi1_transfer_byte(0xFF);
    FLASH_CS_HIGH();
    while (SPI_GetFlagStatus(SPI1, SPI_FLAG_RXNE) == SET)
        (void)SPI_ReceiveData(SPI1);

    /* Now read JEDEC ID -- should be 0xEF4018 for W25Q128 */
        /* JEDEC ID retry: first read may return 0xFFFFFF if GPIOB clock
     * was not yet stable. Retry up to 3 times with a small delay. */
    uint32_t id = 0;
    for (int retry = 0; retry < 3; retry++)
    {
        if (retry > 0) vTaskDelay(pdMS_TO_TICKS(10));
        id = w25q128_read_jedec_id();
        uint8_t  mfr_r  = (uint8_t)((id >> 16) & 0xFF);
        /* Only check capacity byte (0x18 = 128Mbit = 16MB).
         * Manufacturer ID varies by board (Winbond 0xEF or compatible 0x52 etc.).
         * Self-test verifies actual read/write works, so this check is just
         * a sanity guard that a Flash chip is present at all. */
        uint8_t cap_r = (uint8_t)(id & 0xFF);
        if (cap_r == 0x18 && mfr_r != 0xFF)
            break;
        printf("[W25Q128] JEDEC retry %d/3: 0x%06lX\n", retry+1, (unsigned long)id);
        if (retry == 2)
        {
            printf("[W25Q128] init failed: no Flash response (JEDEC=0x%06lX)\n", (unsigned long)id);
            return false;
        }
    }


    printf("[W25Q128] init OK: JEDEC=0x%06lX (%02X, 16MB)\n",
           (unsigned long)id, (unsigned int)((id >> 16) & 0xFF));
    return true;
}

uint32_t w25q128_read_jedec_id(void)
{
    FLASH_CS_LOW();
    spi1_transfer_byte(W25Q128_CMD_JEDEC_ID);
    uint8_t mfr  = spi1_transfer_byte(0xFF);
    uint8_t type = spi1_transfer_byte(0xFF);
    uint8_t cap  = spi1_transfer_byte(0xFF);
    FLASH_CS_HIGH();
    return ((uint32_t)mfr << 16) | ((uint32_t)type << 8) | cap;
}

bool w25q128_read(uint32_t addr, void *buf, uint32_t len)
{
    if (buf == NULL || len == 0)
        return false;
    if (addr + len > W25Q128_FLASH_SIZE)
    {
        printf("[W25Q128] read out of range: addr=0x%lX len=%lu\n",
               (unsigned long)addr, (unsigned long)len);
        return false;
    }

    FLASH_CS_LOW();
    spi1_transfer_byte(W25Q128_CMD_READ_DATA);
    spi1_transfer_byte((addr >> 16) & 0xFF);
    spi1_transfer_byte((addr >>  8) & 0xFF);
    spi1_transfer_byte((addr      ) & 0xFF);

    uint8_t *p = (uint8_t *)buf;
    for (uint32_t i = 0; i < len; i++)
        p[i] = spi1_transfer_byte(0xFF);

    FLASH_CS_HIGH();
    return true;
}


static bool write_page(uint32_t addr, const uint8_t *data, uint32_t len)
{
    write_enable();

    FLASH_CS_LOW();
    spi1_transfer_byte(W25Q128_CMD_PAGE_PROGRAM);
    spi1_transfer_byte((addr >> 16) & 0xFF);
    spi1_transfer_byte((addr >>  8) & 0xFF);
    spi1_transfer_byte((addr      ) & 0xFF);
    for (uint32_t i = 0; i < len; i++)
        spi1_transfer_byte(data[i]);
    FLASH_CS_HIGH();

    
    return wait_not_busy(10);
}

bool w25q128_write(uint32_t addr, const void *buf, uint32_t len)
{
    if (buf == NULL || len == 0)
        return false;
    if (addr + len > W25Q128_FLASH_SIZE)
    {
        printf("[W25Q128] write out of range\n");
        return false;
    }

    const uint8_t *p   = (const uint8_t *)buf;
    uint32_t       pos = 0;

    while (pos < len)
    {
        
        uint32_t page_offset = (addr + pos) % W25Q128_PAGE_SIZE;
        uint32_t page_remain = W25Q128_PAGE_SIZE - page_offset;
        uint32_t write_len   = (len - pos < page_remain) ? (len - pos) : page_remain;

        if (!write_page(addr + pos, p + pos, write_len))
        {
            printf("[W25Q128] write_page failed at 0x%lX\n", (unsigned long)(addr + pos));
            return false;
        }
        pos += write_len;
    }
    return true;
}

bool w25q128_erase_sector(uint32_t addr)
{
    
    if (addr % W25Q128_SECTOR_SIZE != 0)
    {
        printf("[W25Q128] erase_sector: addr 0x%lX not sector-aligned\n", (unsigned long)addr);
        return false;
    }
    if (addr >= W25Q128_FLASH_SIZE)
    {
        printf("[W25Q128] erase_sector: addr out of range\n");
        return false;
    }

    write_enable();

    FLASH_CS_LOW();
    spi1_transfer_byte(W25Q128_CMD_SECTOR_ERASE);
    spi1_transfer_byte((addr >> 16) & 0xFF);
    spi1_transfer_byte((addr >>  8) & 0xFF);
    spi1_transfer_byte((addr      ) & 0xFF);
    FLASH_CS_HIGH();

    
    return wait_not_busy(500);
}


bool w25q128_self_test(void)
{
    printf("[W25Q128] self test start...\n");

    
    const uint32_t TEST_ADDR = 0x001000;

    
    if (!w25q128_erase_sector(TEST_ADDR))
    {
        printf("[W25Q128] self test FAIL: erase\n");
        return false;
    }

   
    uint8_t buf[32];
    memset(buf, 0x00, sizeof(buf));
    w25q128_read(TEST_ADDR, buf, sizeof(buf));
    for (int i = 0; i < (int)sizeof(buf); i++)
    {
        if (buf[i] != 0xFF)
        {
            printf("[W25Q128] self test FAIL: erase verify at byte %d (got 0x%02X)\n", i, buf[i]);
            return false;
        }
    }

    
    uint8_t wr[32];
    for (int i = 0; i < (int)sizeof(wr); i++)
        wr[i] = (uint8_t)(0xA0 + i);

    if (!w25q128_write(TEST_ADDR, wr, sizeof(wr)))
    {
        printf("[W25Q128] self test FAIL: write\n");
        return false;
    }

    
    memset(buf, 0x00, sizeof(buf));
    w25q128_read(TEST_ADDR, buf, sizeof(buf));
    if (memcmp(buf, wr, sizeof(wr)) != 0)
    {
        printf("[W25Q128] self test FAIL: readback mismatch\n");
        for (int i = 0; i < (int)sizeof(buf); i++)
            printf("  [%d] wr=0x%02X rd=0x%02X %s\n", i, wr[i], buf[i],
                   wr[i] == buf[i] ? "OK" : "FAIL");
        return false;
    }

    printf("[W25Q128] self test PASS (erase + write + read all OK)\n");
    return true;
}
