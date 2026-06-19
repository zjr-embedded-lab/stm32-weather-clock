#include <stdio.h>
#include <string.h>
#include "storage.h"
#include "w25q128.h"



#define STORAGE_MAGIC   0xA5A55A5AU


static const uint32_t crc32_table[16] = {
    0x00000000, 0x1DB71064, 0x3B6E20C8, 0x26D930AC,
    0x76DC4190, 0x6B6B51F4, 0x4DB26158, 0x5005713C,
    0xEDB88320, 0xF00F9344, 0xD6D6A3E8, 0xCB61B38C,
    0x9B64C2B0, 0x86D3D2D4, 0xA00AE278, 0xBDBDF21C,
};

uint32_t storage_crc32(const void *data, uint32_t len)
{
    const uint8_t *p = (const uint8_t *)data;
    uint32_t crc = 0xFFFFFFFFU;
    for (uint32_t i = 0; i < len; i++)
    {
        crc ^= p[i];
        crc = (crc >> 4) ^ crc32_table[crc & 0x0F];
        crc = (crc >> 4) ^ crc32_table[crc & 0x0F];
    }
    return crc ^ 0xFFFFFFFFU;
}



bool storage_init(void)
{
    /* w25q128_init() is already called in board_init().
     * storage_init() just confirms the driver is ready. */
    return true;
}

bool storage_load(uint32_t addr, void *buf, uint32_t size)
{
    if (buf == NULL || size == 0)
        return false;

    
    uint32_t magic_rd, size_rd;

    if (!w25q128_read(addr, &magic_rd, 4))
        return false;
    if (!w25q128_read(addr + 4, &size_rd, 4))
        return false;

   
    if (magic_rd != STORAGE_MAGIC)
    {
    /* Not initialized yet -- caller will write defaults */
    return false;
    }

    
    if (size_rd != size)
    {
        printf("[STORAGE] load 0x%06lX: size mismatch (flash=%lu, expect=%lu)\n",
               (unsigned long)addr, (unsigned long)size_rd, (unsigned long)size);
        return false;
    }

    
    if (!w25q128_read(addr + 8, buf, size))
        return false;

    
    uint32_t crc_stored;
    if (!w25q128_read(addr + 8 + size, &crc_stored, 4))
        return false;

    
    uint8_t header[8];
    memcpy(header,     &magic_rd, 4);
    memcpy(header + 4, &size_rd,  4);

    uint32_t crc_calc = storage_crc32(header, 8); 
    { 
        uint8_t tmp[8 + 1024];
        if (size <= 1024)
        {
            memcpy(tmp, header, 8);
            memcpy(tmp + 8, buf, size);
            crc_calc = storage_crc32(tmp, 8 + size);
        }
        else
        {
            crc_calc = storage_crc32(header, 8);
            printf("[STORAGE] load: data size %lu > 512, not supported\n",
                   (unsigned long)size);
            return false;
        }
    }

    if (crc_calc != crc_stored)
    {
        printf("[STORAGE] load 0x%06lX: CRC mismatch (calc=0x%08lX stored=0x%08lX)\n",
               (unsigned long)addr, (unsigned long)crc_calc, (unsigned long)crc_stored);
        return false;
    }

    return true;
}

bool storage_save(uint32_t addr, const void *buf, uint32_t size)
{
    if (buf == NULL || size == 0)
        return false;
    if (size > 1024)
    {
        printf("[STORAGE] save: size %lu too large\n", (unsigned long)size);
        return false;
    }

    
    uint32_t magic = STORAGE_MAGIC;
    uint32_t sz    = size;

   
    uint8_t tmp[8 + 1024];
    memcpy(tmp,     &magic, 4);
    memcpy(tmp + 4, &sz,    4);
    memcpy(tmp + 8, buf,    size);
    uint32_t crc = storage_crc32(tmp, 8 + size);

    
    if (!w25q128_erase_sector(addr))
    {
        printf("[STORAGE] save 0x%06lX: erase failed\n", (unsigned long)addr);
        return false;
    }

    
    if (!w25q128_write(addr, tmp, 8 + size))
    {
        printf("[STORAGE] save 0x%06lX: write data failed\n", (unsigned long)addr);
        return false;
    }

   
    if (!w25q128_write(addr + 8 + size, &crc, 4))
    {
        printf("[STORAGE] save 0x%06lX: write CRC failed\n", (unsigned long)addr);
        return false;
    }

    return true;
}
