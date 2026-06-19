#ifndef __OTA_H__
#define __OTA_H__

#include <stdbool.h>
#include <stdint.h>

/*
 * ota.h -- OTA 固件升级模块
 *
 * 使用方式（串口命令）：
 *   ota http://192.168.1.100/firmware.bin
 *
 * 升级流程：
 *   1. ESP-AT AT+HTTPCLIENT 分块下载固件到 W25Q128（0x100000）
 *   2. 计算 CRC32 校验
 *   3. 在内部 Flash Sector2（0x08008000）写入 OTA 标志
 *   4. NVIC_SystemReset() 复位
 *   5. Bootloader 检测到标志，把固件从 W25Q128 复制到 0x08020000
 *   6. 跳转执行新 App
 */

/* 执行 OTA 升级，url 为 HTTP 地址，返回前会复位（成功）或打印错误（失败） */
void ota_start(const char *url);

/* 供 cmd.c 调用的便捷接口 */
void ota_run(const char *url);
extern volatile bool g_ota_in_progress;

#endif /* __OTA_H__ */
