#include <stdbool.h>
#include <stdint.h>
#include <string.h>
#include <stdio.h>
#include <time.h>
#include "FreeRTOS.h"
#include "task.h"
#include "semphr.h"
#include "stm32f4xx.h"
#include "esp_at.h"

#define ESP_AT_DEBUG    0  /* set to 1 to enable raw AT command logging */

#define ARRAY_SIZE(arr) (sizeof(arr) / sizeof((arr)[0]))

typedef enum
{
    AT_ACK_NONE,
    AT_ACK_OK,
    AT_ACK_ERROR,
    AT_ACK_BUSY,
    AT_ACK_READY,
} at_ack_t;

typedef struct
{
    at_ack_t ack;
    const char *string;
} at_ack_match_t;

static const at_ack_match_t at_ack_matches[] = 
{
    {AT_ACK_OK, "OK\r\n"},
    {AT_ACK_ERROR, "ERROR\r\n"},
    {AT_ACK_BUSY, "busy bus\r\n"},
    {AT_ACK_READY, "ready\r\n"},
};

static char *rxline;
static char rxbuf[2048];  /* 2048: enough for AT+CWLAP with 20+ APs */
static uint32_t rxlen;
static at_ack_t rxack;
static SemaphoreHandle_t at_ack_sempahore;

bool esp_at_write_command(const char *command, uint32_t timeout);
static bool esp_at_wait_boot(uint32_t timeout);
static bool esp_at_wait_ready(uint32_t timeout);

/* ===== HTTP Streaming Mode (for OTA binary download) ===== */
typedef void (*http_stream_cb_t)(const uint8_t *data, uint32_t len);
static volatile http_stream_cb_t g_stream_cb   = NULL;
static volatile bool             g_stream_done = false;
static volatile bool             g_stream_ok   = false;

static enum { SSM_HUNT, SSM_MATCH, SSM_DIGITS, SSM_DATA } g_ssm = SSM_HUNT;
static const char K_PFX[] = "+HTTPCLIENT:";
#define K_PFXLEN 12
static uint8_t  g_ssm_mpos      = 0;
static uint32_t g_ssm_remaining = 0;
#define STREAM_STAGE_SZ 256
static uint8_t  g_stage[STREAM_STAGE_SZ];
static uint32_t g_stage_pos = 0;
static uint8_t  g_ok_seq = 0;  /* tracks \r\nOK pattern */

static void stream_flush_stage(void)
{
    if (g_stage_pos > 0 && g_stream_cb)
        g_stream_cb(g_stage, g_stage_pos);
    g_stage_pos = 0;
}

/* Called from UART ISR when streaming mode is active */
static void stream_feed(uint8_t ch)
{
    switch (g_ssm)
    {
    case SSM_HUNT:
        /* Detect end-of-transfer: \r\nOK\r\n */
        if      (g_ok_seq == 0 && ch == '\r') g_ok_seq = 1;
        else if (g_ok_seq == 1 && ch == '\n') g_ok_seq = 2;
        else if (g_ok_seq == 2 && ch == 'O')  g_ok_seq = 3;
        else if (g_ok_seq == 3 && ch == 'K')  { g_stream_done = true; g_stream_ok = true; return; }
        else if (g_ok_seq == 2 && ch == 'E')  { g_stream_done = true; g_stream_ok = false; return; }
        else g_ok_seq = (ch == '\r') ? 1 : 0;
        if (ch == '+') { g_ssm = SSM_MATCH; g_ssm_mpos = 1; }
        break;
    case SSM_MATCH:
        if (ch == K_PFX[g_ssm_mpos]) {
            g_ssm_mpos++;
            if (g_ssm_mpos >= K_PFXLEN) { g_ssm = SSM_DIGITS; g_ssm_remaining = 0; }
        } else {
            g_ssm = SSM_HUNT; g_ssm_mpos = 0; g_ok_seq = 0;
        }
        break;
    case SSM_DIGITS:
        if (ch >= '0' && ch <= '9') g_ssm_remaining = g_ssm_remaining * 10 + (ch - '0');
        else if (ch == ',')         g_ssm = SSM_DATA;
        break;
    case SSM_DATA:
        g_stage[g_stage_pos++] = ch;
        g_ssm_remaining--;
        if (g_stage_pos >= STREAM_STAGE_SZ || g_ssm_remaining == 0) stream_flush_stage();
        if (g_ssm_remaining == 0) { g_ssm = SSM_HUNT; g_ok_seq = 0; }
        break;
    }
}

static void esp_at_io_init(void)
{
    GPIO_PinAFConfig(GPIOA, GPIO_PinSource2, GPIO_AF_USART2);
    GPIO_PinAFConfig(GPIOA, GPIO_PinSource3, GPIO_AF_USART2);
    
    GPIO_InitTypeDef GPIO_InitStructure;
    GPIO_StructInit(&GPIO_InitStructure);
    GPIO_InitStructure.GPIO_Mode = GPIO_Mode_AF;
    GPIO_InitStructure.GPIO_Speed = GPIO_High_Speed;
    GPIO_InitStructure.GPIO_Pin = GPIO_Pin_2 | GPIO_Pin_3;
    GPIO_Init(GPIOA, &GPIO_InitStructure);
}

static void esp_at_usart_init(void)
{
    USART_InitTypeDef USART_InitStructure;
    USART_StructInit(&USART_InitStructure);

    USART_InitStructure.USART_BaudRate = 115200;
    USART_InitStructure.USART_HardwareFlowControl = USART_HardwareFlowControl_None;
    USART_InitStructure.USART_Mode = USART_Mode_Rx | USART_Mode_Tx;
    USART_InitStructure.USART_Parity = USART_Parity_No;
    USART_InitStructure.USART_StopBits = USART_StopBits_1;
    USART_InitStructure.USART_WordLength = USART_WordLength_8b;
    
    USART_Init(USART2, &USART_InitStructure);
    USART_DMACmd(USART2, USART_DMAReq_Tx, ENABLE);
    USART_ITConfig(USART2, USART_IT_RXNE, ENABLE);
    USART_Cmd(USART2, ENABLE);
}

static void esp_at_dma_init(void)
{
    DMA_InitTypeDef DMA_InitStruct;
    DMA_StructInit(&DMA_InitStruct);
    DMA_InitStruct.DMA_Channel = DMA_Channel_4;
    DMA_InitStruct.DMA_PeripheralBaseAddr = (uint32_t)&USART2->DR;
    DMA_InitStruct.DMA_DIR = DMA_DIR_MemoryToPeripheral;
    DMA_InitStruct.DMA_PeripheralInc = DMA_PeripheralInc_Disable;
    DMA_InitStruct.DMA_PeripheralDataSize = DMA_PeripheralDataSize_Byte;
    DMA_InitStruct.DMA_MemoryInc = DMA_MemoryInc_Enable;
    DMA_InitStruct.DMA_MemoryDataSize = DMA_MemoryDataSize_Byte;
    DMA_InitStruct.DMA_Mode = DMA_Mode_Normal;
    DMA_InitStruct.DMA_Priority = DMA_Priority_Medium;
    DMA_InitStruct.DMA_FIFOMode = DMA_FIFOMode_Enable;
    DMA_InitStruct.DMA_FIFOThreshold = DMA_FIFOThreshold_Full;
    DMA_InitStruct.DMA_MemoryBurst = DMA_MemoryBurst_INC8;
    DMA_InitStruct.DMA_PeripheralBurst = DMA_PeripheralBurst_Single;
    DMA_Init(DMA1_Stream6, &DMA_InitStruct);
}

static void esp_at_int_init(void)
{
    NVIC_InitTypeDef NVIC_InitStructure;
    NVIC_InitStructure.NVIC_IRQChannel = USART2_IRQn;
    NVIC_InitStructure.NVIC_IRQChannelPreemptionPriority = 5;
    NVIC_InitStructure.NVIC_IRQChannelSubPriority = 0;
    NVIC_InitStructure.NVIC_IRQChannelCmd = ENABLE;
    NVIC_Init(&NVIC_InitStructure);
    NVIC_SetPriority(USART2_IRQn, 5);
}

static void esp_at_lowlevel_init(void)
{
    esp_at_usart_init();
    esp_at_dma_init();
    esp_at_int_init();
    esp_at_io_init();
}

bool esp_at_init(void)
{
    at_ack_sempahore = xSemaphoreCreateBinary();
    configASSERT(at_ack_sempahore);
    
    esp_at_lowlevel_init();
    
    if (!esp_at_wait_boot(3000))
        return false;
    if (!esp_at_write_command("AT+RESTORE\r\n", 2000))
        return false;
    if (!esp_at_wait_ready(5000))
        return false;
    
    return true;
}

static void esp_at_usart_write(const char *data)
{
    uint32_t len = strlen(data);
    
    DMA1_Stream6->M0AR = (uint32_t)data;
    DMA1_Stream6->NDTR = len;

    DMA_ClearFlag(DMA1_Stream6, DMA_FLAG_TCIF6);
    DMA_Cmd(DMA1_Stream6, ENABLE);
}

static at_ack_t match_internal_ack(const char *str)
{
    for (uint32_t i = 0; i < ARRAY_SIZE(at_ack_matches); i++)
    {
        if (strcmp(str, at_ack_matches[i].string) == 0)
            return at_ack_matches[i].ack;
    }
    
    return AT_ACK_NONE;
}

static at_ack_t esp_at_usart_wait_receive(uint32_t timeout)
{
    rxlen = 0;
    rxline = rxbuf;

    bool acked = xSemaphoreTake(at_ack_sempahore, pdMS_TO_TICKS(timeout)) == pdPASS;

    if (!acked)
    {
        /* Timeout: drain any stale semaphore that may arrive late
         * (e.g. AT+CWLAP OK arriving after 8s timeout).
         * Without this, the next command would consume the stale token
         * and return immediately with wrong data, causing board reset. */
        xSemaphoreTake(at_ack_sempahore, pdMS_TO_TICKS(200));
    }
    return acked ? rxack : AT_ACK_NONE;
}

static bool esp_at_wait_ready(uint32_t timeout)
{
    return esp_at_usart_wait_receive(timeout) == AT_ACK_READY;
}

bool esp_at_write_command(const char *command, uint32_t timeout)
{
    /* OTA streaming mode: reject all AT commands to prevent
     * timer callbacks from sending responses that corrupt the stream */
    if (g_stream_cb != NULL) return false;

#if ESP_AT_DEBUG
    printf("[DEBUG] Send: %s\n", command);
#endif

    esp_at_usart_write(command);
    at_ack_t ack = esp_at_usart_wait_receive(timeout);

#if ESP_AT_DEBUG
    printf("[DEBUG] Response:\n%s\n", rxbuf);
#endif

    return ack == AT_ACK_OK;
}

const char *esp_at_get_response(void)
{
    return rxbuf;
}

static bool esp_at_wait_boot(uint32_t timeout)
{
    for (int t = 0; t < timeout; t += 100)
    {
        if (esp_at_write_command("AT\r\n", 100))
            return true;
    }
    
    return false;
}

bool esp_at_wifi_init(void)
{
    return esp_at_write_command("AT+CWMODE=1\r\n", 2000);
}

bool esp_at_connect_wifi(const char *ssid, const char *pwd, const char *mac)
{
    if (ssid == NULL || pwd == NULL)
        return false;
    
    char *cmd = rxbuf;
    int len = snprintf(cmd, sizeof(rxbuf), "AT+CWJAP=\"%s\",\"%s\"\r\n", ssid, pwd);
    if (mac)
        snprintf(cmd + len, sizeof(rxbuf) - len, ",\"%s\"", mac);
    
    return esp_at_write_command(cmd, 5000);
}

static bool parse_cwstate_response(const char *response, esp_wifi_info_t *info)
{
//    AT+CWSTATE?
//    +CWSTATE:2,"Xiaomi Mi MIX 3_5577"

//    OK
	response = strstr(response, "+CWSTATE:");
	if (response == NULL)
		return false;
	
	int wifi_state;
	if (sscanf(response, "+CWSTATE:%d,\"%63[^\"]", &wifi_state, info->ssid) != 2)
		return false;
	
	info->connected = (wifi_state == 2);
	
	return true;
}

static bool parse_cwjap_response(const char *response, esp_wifi_info_t *info)
{
//    AT+CWJAP?
//    +CWJAP:"Xiaomi Mi MIX 3_5577","da:b5:3a:e3:2f:60",9,-48,0,1,3,0,1

//    OK
	response = strstr(response, "+CWJAP:");
	if (response == NULL)
		return false;
	
	if (sscanf(response, "+CWJAP:\"%63[^\"]\",\"%17[^\"]\",%d,%d", info->ssid, info->bssid, &info->channel, &info->rssi) != 4)
		return false;
	
	return true;
}

bool esp_at_get_wifi_info(esp_wifi_info_t *info)
{
    if (!esp_at_write_command("AT+CWSTATE?\r\n", 2000))
        return false;
    
    if (!parse_cwstate_response(esp_at_get_response(), info))
        return false;
    
    if (info->connected == true)
    {
        if (!esp_at_write_command("AT+CWJAP?\r\n", 2000))
            return false;
        
        if (!parse_cwjap_response(esp_at_get_response(), info))
            return false;
    }
    
    return true;
}

int esp_at_get_cwstate(void)
{
    if (!esp_at_write_command("AT+CWSTATE?\r\n", 2000))
        return -1;
    const char *resp = strstr(esp_at_get_response(), "+CWSTATE:");
    if (resp == NULL)
        return -1;
    int state = -1;
    sscanf(resp, "+CWSTATE:%d", &state);
    return state;
}

bool wifi_is_connected(void)
{
    esp_wifi_info_t info;
    if (esp_at_get_wifi_info(&info))
    {
        return info.connected;
    }
    return false;
}

bool esp_at_sntp_init(void)
{
    if (!esp_at_write_command("AT+CIPSNTPCFG=1,8\r\n", 2000))
        return false;
    
    return true;
}

static uint8_t month_str_to_num(const char *month_str)
{
	const char *months[] = {"Jan", "Feb", "Mar", "Apr", "May", "Jun", 
		"Jul", "Aug", "Sep", "Oct", "Nov", "Dec"};
	for (uint8_t i = 0; i < 12; i++)
	{
		if (strcmp(month_str, months[i]) == 0)
		{
			return i + 1;
		}
	}
	return 0;
}


static uint8_t weekday_str_to_num(const char *weekday_str)
{
	const char *weekdays[] = {"Mon", "Tue", "Wed", "Thu", "Fri", "Sat", "Sun"};
	for (uint8_t i = 0; i < 7; i++) {
		if (strcmp(weekday_str, weekdays[i]) == 0)
		{
			return i + 1;
		}
	}
	return 0;
}

static bool parse_cipsntptime_response(const char *response, esp_date_time_t *date)
{
//	AT+CIPSNTPTIME?
//	+CIPSNTPTIME:Sun Jul 27 14:07:19 2025
//	OK
	char weekday_str[8];
	char month_str[4];
	response = strstr(response, "+CIPSNTPTIME:");
	if (sscanf(response, "+CIPSNTPTIME:%3s %3s %hhu %hhu:%hhu:%hhu %hu", 
			   weekday_str, month_str, 
			   &date->day, &date->hour, &date->minute, &date->second, &date->year) != 7)
		return false;
	
	date->weekday = weekday_str_to_num(weekday_str);
	date->month = month_str_to_num(month_str);
	
	return true;
}

bool esp_at_sntp_get_time(esp_date_time_t *date)
{
    if (!esp_at_write_command("AT+CIPSNTPTIME?\r\n", 2000))
        return false;
    
    if (!parse_cipsntptime_response(esp_at_get_response(), date))
        return false;
    
    return true;
}

const char *esp_at_http_get(const char *url)
{
//    AT+HTTPCLIENT=2,1,"https://api.seniverse.com/v3/weather/now.json?key=SfRic8Wmp-Qh3OeFk&location=WTEMH46Z5N09&language=en&unit=c",,,2
//    +HTTPCLIENT:261,{"results":[{"location":{"id":"WTEMH46Z5N09","name":"Hefei","country":"CN","path":"Hefei,Hefei,Anhui,China","timezone":"Asia/Shanghai","timezone_offset":"+08:00"},"now":{"text":"Cloudy","code":"4","temperature":"32"},"last_update":"2025-07-26T16:30:00+08:00"}]}

//    OK
    char *txbuf = rxbuf;
    snprintf(txbuf, sizeof(rxbuf), "AT+HTTPCLIENT=2,1,\"%s\",,,2\r\n", url);
    bool ret = esp_at_write_command(txbuf, 5000);
    return ret ? esp_at_get_response() : NULL;
}

void USART2_IRQHandler(void)
{    
    if (USART_GetITStatus(USART2, USART_IT_RXNE) == SET)
    {
        uint8_t _byte = (uint8_t)USART_ReceiveData(USART2);
        if (g_stream_cb != NULL)
        {
            /* Streaming mode: route bytes to state machine, not rxbuf */
            stream_feed(_byte);
            USART_ClearITPendingBit(USART2, USART_IT_RXNE);
            return;
        }
        if (rxlen < sizeof(rxbuf) - 1)
        {
            rxbuf[rxlen++] = _byte;
            if (rxbuf[rxlen - 1] == '\n')
            {
                rxbuf[rxlen] = '\0';
                at_ack_t ack = match_internal_ack(rxline);
                if (ack != AT_ACK_NONE)
                {
                    rxack = ack;
                    BaseType_t pxHigherPriorityTaskWoken;
                    xSemaphoreGiveFromISR(at_ack_sempahore, &pxHigherPriorityTaskWoken);
                    portYIELD_FROM_ISR(pxHigherPriorityTaskWoken);
                }
                rxline = rxbuf + rxlen;
            }
        }

        USART_ClearITPendingBit(USART2, USART_IT_RXNE);
    }
}

bool esp_at_scan_wifi_raw(void)
{
    /* AT+CWLAP takes up to 6 seconds to scan all channels */
    return esp_at_write_command("AT+CWLAP\r\n", 8000);
}

int esp_at_scan_wifi(esp_ap_info_t *ap_list, int max_count)
{
    if (ap_list == NULL || max_count <= 0)
        return 0;

    if (!esp_at_scan_wifi_raw())
        return 0;

    /* Parse lines like:
     * +CWLAP:(4,"MySSID",-55,"aa:bb:cc:dd:ee:ff",1,0,0,...)
     */
    const char *p = esp_at_get_response();
    int found = 0;

    while (found < max_count && p != NULL)
    {
        p = strstr(p, "+CWLAP:(");
        if (p == NULL)
            break;

        int  rssi = 0;
        char ssid[64] = {0};

        /* Format: +CWLAP:(<auth>,"<ssid>",<rssi>,...) */
        const char *after_paren = strchr(p, '(');
        if (after_paren == NULL) break;
        after_paren++;

        /* Skip auth number and comma */
        const char *quote1 = strchr(after_paren, '"');
        if (quote1 == NULL) break;
        quote1++;  /* now at start of SSID */

        const char *quote2 = strchr(quote1, '"');
        if (quote2 == NULL) break;

        int ssid_len = (int)(quote2 - quote1);
        if (ssid_len > 63) ssid_len = 63;
        memcpy(ssid, quote1, ssid_len);
        ssid[ssid_len] = '\0';

        /* After closing quote: ,"<rssi>",... */
        if (*(quote2 + 1) == ',')
            sscanf(quote2 + 2, "%d", &rssi);

        if (ssid_len > 0)
        {
            memcpy(ap_list[found].ssid, ssid, sizeof(ap_list[found].ssid));
            ap_list[found].rssi = rssi;
            found++;
        }
        p = quote2 + 1;
    }

    return found;
}

/* ===== Public streaming API ===== */

void esp_at_stream_start(void (*cb)(const uint8_t *data, uint32_t len))
{
    g_stream_cb     = cb;
    g_stream_done   = false;
    g_stream_ok     = false;
    g_ssm           = SSM_HUNT;
    g_ssm_mpos      = 0;
    g_ssm_remaining = 0;
    g_stage_pos     = 0;
    g_ok_seq        = 0;
}

bool esp_at_stream_wait(uint32_t timeout_ms)
{
    uint32_t elapsed = 0;
    while (!g_stream_done && elapsed < timeout_ms)
    {
        vTaskDelay(pdMS_TO_TICKS(50));
        elapsed += 50;
    }
    stream_flush_stage();  /* flush any remaining staged data */
    g_stream_cb = NULL;    /* disable streaming mode */
    return g_stream_done && g_stream_ok;
}

/* Send raw bytes to ESP (no wait for response -- caller handles response) */
void esp_at_send_raw(const char *cmd)
{
    while (*cmd)
    {
        while (USART_GetFlagStatus(USART2, USART_FLAG_TXE) == RESET);
        USART_SendData(USART2, (uint8_t)*cmd++);
    }
}

bool esp_at_stream_is_done(void) { return g_stream_done; }
bool esp_at_stream_is_ok(void)   { return g_stream_ok; }
void esp_at_stream_stop(void)    { stream_flush_stage(); g_stream_cb = NULL; }
