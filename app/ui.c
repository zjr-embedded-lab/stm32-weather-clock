#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include "FreeRTOS.h"
#include "task.h"
#include "queue.h"
#include "st7789.h"
#include "ui.h"
#include "font.h"
#include "image.h"
#include "lvgl.h"
#include "lv_port_disp.h"
#include "page.h"

typedef enum
{
    UI_ACTION_FILL_COLOR,
    UI_ACTION_WRITE_STRING,
    UI_ACTION_DRAW_IMAGE,
} ui_action_t;

typedef struct
{
    ui_action_t action;
    union
    {
        struct
        {
            uint16_t x;
            uint16_t y;
            uint16_t width;
            uint16_t height;
            uint16_t color;
        } fill_color;
        struct
        {
            uint16_t x;
            uint16_t y;
            char str[UI_STR_MAX];
            uint16_t color;
            uint16_t bg_color;
            const font_t *font;
        } write_string;
        struct
        {
            uint16_t x;
            uint16_t y;
            const image_t *image;
        } draw_image;
    };
} ui_message_t;

static QueueHandle_t ui_queue;

static uint32_t lv_freertos_tick_get(void)
{
    return (uint32_t)xTaskGetTickCount();
}

static void ui_func(void *param)
{
    (void)param;

    /* 1. 屏初始化(SPI + DMA) */
    st7789_init();

    /* 2. LVGL 内核 + tick + 显示驱动 */
    lv_init();
    lv_tick_set_cb(lv_freertos_tick_get);
    lv_port_disp_init();

    /* 3. 建好时钟主页面的 widget 树(只在本任务里做) */
    main_page_create();

    /* 4. 主循环:先应用 workqueue 任务攒下的脏数据,再让 LVGL 渲染 */
    while (1)
    {
        main_page_apply_updates();   /* 把别的任务写进来的新数据刷到 widget */
        lv_timer_handler();          /* LVGL 渲染 / 动画 / 输入处理 */
        vTaskDelay(pdMS_TO_TICKS(5));
    }
}

void ui_init(void)
{
    /* 先把主页面的共享状态(互斥锁)建好,再创建任务,
     * 避免 app_init 的定时器抢先调用 redraw_* 时锁还不存在。*/
    main_page_state_init();

    ui_queue = xQueueCreate(16, sizeof(ui_message_t));
    configASSERT(ui_queue);

    /* 栈从 1024 提到 4096 字(=16KB):
     *   - 1024 字渲染时会爆栈;
     *   - 8192 字(32KB)又会把 56KB 的 FreeRTOS 堆吃光(init 任务已占 16KB);
     *   - 4096 字对 LVGL v9 部分缓冲软件渲染足够,并给天气 HTTP 缓冲留余量。
     * 调好后建议用 uxTaskGetStackHighWaterMark 确认实际余量。*/
    xTaskCreate(ui_func, "ui", 4096, NULL, 8, NULL);
}

/* ---- 以下旧的手动绘制接口保留以兼容 welcome/wifi/error 页;
 *      新时钟主页不再走这条路。---- */
void ui_fill_color(uint16_t x, uint16_t y, uint16_t width, uint16_t height, uint16_t color)
{
    ui_message_t msg;
    msg.action = UI_ACTION_FILL_COLOR;
    msg.fill_color.x = x;
    msg.fill_color.y = y;
    msg.fill_color.width = width;
    msg.fill_color.height = height;
    msg.fill_color.color = color;
    xQueueSend(ui_queue, &msg, portMAX_DELAY);
}

void ui_write_string(uint16_t x, uint16_t y, const char *str, uint16_t color, uint16_t bg_color, const font_t *font)
{
    if (str == NULL) return;
    ui_message_t msg;
    msg.action = UI_ACTION_WRITE_STRING;
    msg.write_string.x = x;
    msg.write_string.y = y;
    msg.write_string.color = color;
    msg.write_string.bg_color = bg_color;
    msg.write_string.font = font;
    strncpy(msg.write_string.str, str, UI_STR_MAX - 1);
    msg.write_string.str[UI_STR_MAX - 1] = '\0';
    xQueueSend(ui_queue, &msg, portMAX_DELAY);
}

void ui_draw_image(uint16_t x, uint16_t y, const image_t *image)
{
    if (image == NULL) return;
    ui_message_t msg;
    msg.action = UI_ACTION_DRAW_IMAGE;
    msg.draw_image.x = x;
    msg.draw_image.y = y;
    msg.draw_image.image = image;
    xQueueSend(ui_queue, &msg, portMAX_DELAY);
}
