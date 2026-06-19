#include <stdio.h>
#include <string.h>
#include <stdint.h>
#include <stdbool.h>
#include "stm32f4xx.h"
#include "FreeRTOS.h"
#include "task.h"
#include "esp_at.h"
#include "w25q128.h"
#include "ota_flag.h"
#include "ota.h"
#include "app.h"
#include "ui.h"
#include "font/font.h"

/*
 * ota.c -- OTA firmware upgrade, ring-buffer design
 *
 * ISR  --> ring buffer (byte-safe, no FreeRTOS calls)
 * Task <-- ring buffer --> Flash write (task context, safe to vTaskDelay)
 */

volatile bool g_ota_in_progress = false;

/* ======= Ring buffer (ISR writes, task reads) ======================= */
#define RING_SZ  8192u
static uint8_t g_ring[RING_SZ] __attribute__((section(".ccmram")));
static volatile uint32_t g_ring_wr = 0;   /* ISR  advances this */
static volatile uint32_t g_ring_rd = 0;   /* Task advances this */
static volatile bool     g_ring_ovf = false;

/* ISR-safe callback: just push bytes into the ring */
static void ota_isr_cb(const uint8_t *data, uint32_t len)
{
    for (uint32_t i = 0; i < len; i++)
    {
        uint32_t next = (g_ring_wr + 1u) % RING_SZ;
        if (next != g_ring_rd)
        {
            g_ring[g_ring_wr] = data[i];
            g_ring_wr = next;
        }
        else
        {
            g_ring_ovf = true;
        }
    }
}

/* ======= Flash write state (task context only) ====================== */
static uint32_t g_flash_offset      = 0;
static uint32_t g_last_erased_sec   = 0xFFFFFFFFu;
static uint32_t g_crc               = 0xFFFFFFFFu;
static uint32_t g_total_written     = 0;

#define WBUF_SZ 256u
static uint8_t  g_wbuf[WBUF_SZ];
static uint32_t g_wbuf_pos = 0;

static uint32_t crc32_byte(uint32_t crc, uint8_t b)
{
    static const uint32_t t[16] = {
        0x00000000U,0x1DB71064U,0x3B6E20C8U,0x26D930ACU,
        0x76DC4190U,0x6B6B51F4U,0x4DB26158U,0x5005713CU,
        0xEDB88320U,0xF00F9344U,0xD6D6A3E8U,0xCB61B38CU,
        0x9B64C2B0U,0x86D3D2D4U,0xA00AE278U,0xBDBDF21CU,
    };
    crc ^= b;
    crc = (crc >> 4) ^ t[crc & 0x0Fu];
    crc = (crc >> 4) ^ t[crc & 0x0Fu];
    return crc;
}

static bool flush_wbuf(void)
{
    if (g_wbuf_pos == 0) return true;

    uint32_t addr         = OTA_FW_ADDR + g_flash_offset;
    uint32_t start_sec    = addr & ~(W25Q128_SECTOR_SIZE - 1u);
    uint32_t end_sec      = (addr + g_wbuf_pos - 1u) & ~(W25Q128_SECTOR_SIZE - 1u);

    for (uint32_t s = start_sec; s <= end_sec; s += W25Q128_SECTOR_SIZE)
    {
        if (s != g_last_erased_sec)
        {
            if (!w25q128_erase_sector(s)) return false;
            g_last_erased_sec = s;
        }
    }

    if (!w25q128_write(addr, g_wbuf, g_wbuf_pos)) return false;

    for (uint32_t i = 0; i < g_wbuf_pos; i++)
        g_crc = crc32_byte(g_crc, g_wbuf[i]);

    g_flash_offset  += g_wbuf_pos;
    g_total_written += g_wbuf_pos;
    g_wbuf_pos = 0;
    return true;
}

static bool process_byte(uint8_t b)
{
    g_wbuf[g_wbuf_pos++] = b;
    if (g_wbuf_pos >= WBUF_SZ)
        return flush_wbuf();
    return true;
}

/* ======= OTA flag write ============================================= */
static bool write_ota_flag(uint32_t fw_size, uint32_t fw_crc)
{
    FLASH_Unlock();
    FLASH_ClearFlag(FLASH_FLAG_EOP | FLASH_FLAG_OPERR |
                    FLASH_FLAG_WRPERR | FLASH_FLAG_PGAERR | FLASH_FLAG_PGPERR);

    printf("[OTA] erasing flag sector...\n");
    if (FLASH_EraseSector(FLASH_Sector_2, VoltageRange_3) != FLASH_COMPLETE)
    {
        FLASH_Lock(); printf("[OTA] flag erase failed\n"); return false;
    }

    uint32_t addr = OTA_FLAG_ADDR;
    uint32_t words[] = { OTA_FLAG_MAGIC, fw_size, fw_crc, 0xFFFFFFFFu };
    for (int i = 0; i < 4; i++)
    {
        if (FLASH_ProgramWord(addr, words[i]) != FLASH_COMPLETE)
        {
            FLASH_Lock(); printf("[OTA] flag write failed\n"); return false;
        }
        addr += 4;
    }
    FLASH_Lock();

    ota_flag_t *f = (ota_flag_t *)OTA_FLAG_ADDR;
    if (f->magic != OTA_FLAG_MAGIC || f->fw_size != fw_size || f->fw_crc32 != fw_crc)
    {
        printf("[OTA] flag verify failed\n"); return false;
    }
    printf("[OTA] flag written: size=%lu crc=0x%08lX\n",
           (unsigned long)fw_size, (unsigned long)fw_crc);
    return true;
}

/* ======= Main OTA entry ============================================= */
void ota_start(const char *url)
{
    if (!url || !*url) { printf("[OTA] invalid url\n"); return; }

    printf("[OTA] starting: %s\n", url);

    /*
     * Critical UI takeover sequence:
     * 1. Set flag and stop timers (best-effort, async)
     * 2. Suspend ALL FreeRTOS tasks except this one
     * 3. Draw OTA screen with no risk of preemption
     * 4. Resume tasks (they will check g_ota_in_progress and skip UI)
     */
    g_ota_in_progress = true;
    app_suspend_ui();

    /* Suspend scheduler while drawing to prevent any stale task from painting over */
    vTaskSuspendAll();
    {
        printf("[OTA] Flashing... please wait, do not power off\n");
    }
    xTaskResumeAll();

    /* Reset state */
    g_ring_wr = g_ring_rd = 0;
    g_ring_ovf       = false;
    g_flash_offset   = 0;
    g_last_erased_sec= 0xFFFFFFFFu;
    g_crc            = 0xFFFFFFFFu;
    g_total_written  = 0;
    g_wbuf_pos       = 0;

    /* Enable streaming (ISR-safe callback) */
    esp_at_stream_start(ota_isr_cb);

    /* Send command without waiting (response IS the firmware) */
    char cmd[256];
    snprintf(cmd, sizeof(cmd), "AT+HTTPCLIENT=2,0,\"%s\",,,1\r\n", url);
    esp_at_send_raw(cmd);

    printf("[OTA] downloading... (progress every 4KB)\n");

    /* Drain ring buffer in task context while waiting for stream to finish */
    uint32_t elapsed     = 0;
    uint32_t last_report = 0;
    bool     write_ok    = true;

    while (!esp_at_stream_is_done() && elapsed < 180000u)
    {
        /* Drain everything currently in the ring */
        while (g_ring_rd != g_ring_wr)
        {
            uint8_t b = g_ring[g_ring_rd];
            g_ring_rd = (g_ring_rd + 1u) % RING_SZ;
            if (!process_byte(b)) { write_ok = false; break; }
        }
        if (!write_ok) break;
        if (g_ring_ovf)  { printf("[OTA] ring overflow!\n"); break; }

        /* Progress report every 4KB */
        if (g_total_written - last_report >= 4096u)
        {
            printf("[OTA] %lu bytes\n", (unsigned long)g_total_written);
            last_report = g_total_written;
        }

        vTaskDelay(pdMS_TO_TICKS(20));
        elapsed += 20;
    }

    /* Drain remainder */
    while (g_ring_rd != g_ring_wr)
    {
        uint8_t b = g_ring[g_ring_rd];
        g_ring_rd = (g_ring_rd + 1u) % RING_SZ;
        if (!process_byte(b)) { write_ok = false; break; }
    }
    flush_wbuf();

    /* Stop streaming mode */
    esp_at_stream_stop();

    if (!esp_at_stream_is_ok())
    {
        printf("[OTA] stream error or timeout (written=%lu)\n",
               (unsigned long)g_total_written);
        return;
    }
    if (!write_ok)  { printf("[OTA] flash write error\n"); return; }
    if (g_total_written == 0) { printf("[OTA] no data\n"); return; }

    uint32_t final_crc = g_crc ^ 0xFFFFFFFFu;
    printf("[OTA] done: %lu bytes, CRC=0x%08lX\n",
           (unsigned long)g_total_written, (unsigned long)final_crc);

    /* Verify by re-reading */
    printf("[OTA] verifying...\n");
    uint32_t vcrc = 0xFFFFFFFFu;
    uint8_t  vbuf[256];
    for (uint32_t off = 0; off < g_total_written; off += sizeof(vbuf))
    {
        uint32_t chunk = sizeof(vbuf);
        if (off + chunk > g_total_written) chunk = g_total_written - off;
        w25q128_read(OTA_FW_ADDR + off, vbuf, chunk);
        for (uint32_t i = 0; i < chunk; i++)
            vcrc = crc32_byte(vcrc, vbuf[i]);
    }
    vcrc ^= 0xFFFFFFFFu;

    if (vcrc != final_crc)
    {
        printf("[OTA] CRC mismatch: calc=0x%08lX expected=0x%08lX\n",
               (unsigned long)vcrc, (unsigned long)final_crc);
        return;
    }
    printf("[OTA] CRC OK\n");

    if (!write_ota_flag(g_total_written, final_crc)) return;

    printf("[OTA] rebooting into bootloader...\n");

    /* Show flashing screen with scheduler suspended -- persists through Bootloader */
    vTaskSuspendAll();
    {
         printf("[OTA] Downloading... (do not power off)\n");
    }
    xTaskResumeAll();

    vTaskDelay(pdMS_TO_TICKS(300));
    NVIC_SystemReset();
}

void ota_run(const char *url) { ota_start(url); }
