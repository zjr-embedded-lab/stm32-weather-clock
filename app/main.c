#include "FreeRTOS.h"
#include "task.h"
#include "workqueue.h"
#include "app.h"
#include "ui.h"
#include "wifi.h"
#include "page.h"

          
extern void board_lowlevel_init(void);
extern void board_init(void);


/*
 * Initialize board drivers, UI, network, and application timers.
 *
 * Runs as a FreeRTOS task so initialization can use delays and can start other
 * tasks before deleting itself.
 */
 
static void main_init(void *param)
{
    (void)param;

	/* Initialize board peripherals before any application service starts. */
    board_init();

    /*
     * Start the LVGL task and create the main page widgets.
     *
     * UI objects must be created and updated from the LVGL task context.
     */
    ui_init();

    /* Give the UI task time to initialize ST7789, LVGL, and the main page. */
    vTaskDelay(pdMS_TO_TICKS(200));

    /*
     * Connect WiFi and initialize network services.
     *
     * SNTP time synchronization and weather requests depend on WiFi.
     */
    wifi_init();

    /*
     * Start periodic application jobs.
     *
     * Timers post blocking work to the workqueue. Application tasks only update
     * shared UI state; the LVGL task later applies those changes to widgets.
     */
    app_init();

    vTaskDelete(NULL);
}

int main(void)
{
    board_lowlevel_init();
    workqueue_init();

    xTaskCreate(main_init, "init", 4096, NULL, 9, NULL);

    vTaskStartScheduler();

    while (1)
    {
        ; 
    }
}
