#include <stdint.h>
#include <stdio.h>
#include "FreeRTOS.h"
#include "task.h"
#include "stm32f4xx.h"
#include "tim_delay.h"
#include "console.h"
#include "rtc.h"
#include "aht20.h"
#include "w25q128.h"

/*
 * Enable clocks that are required by board drivers.
 *
 * This function runs before the scheduler starts, so it only prepares low-level
 * MCU resources shared by later driver initialization.
 */
void board_lowlevel_init(void)
{
    RCC_AHB1PeriphClockCmd(RCC_AHB1Periph_GPIOA, ENABLE);
    RCC_AHB1PeriphClockCmd(RCC_AHB1Periph_GPIOB, ENABLE);
    RCC_AHB1PeriphClockCmd(RCC_AHB1Periph_GPIOC, ENABLE);
    RCC_AHB1PeriphClockCmd(RCC_AHB1Periph_GPIOD, ENABLE);
    RCC_AHB1PeriphClockCmd(RCC_AHB1Periph_GPIOE, ENABLE);

    RCC_APB2PeriphClockCmd(RCC_APB2Periph_SYSCFG, ENABLE);
    RCC_APB2PeriphClockCmd(RCC_APB2Periph_USART1, ENABLE);
    RCC_APB1PeriphClockCmd(RCC_APB1Periph_USART2, ENABLE);
    RCC_APB1PeriphClockCmd(RCC_APB1Periph_I2C1, ENABLE);
    RCC_APB1PeriphClockCmd(RCC_APB1Periph_I2C2, ENABLE);
    RCC_APB2PeriphClockCmd(RCC_APB2Periph_SPI1, ENABLE);
    RCC_APB1PeriphClockCmd(RCC_APB1Periph_SPI2, ENABLE);
    RCC_APB1PeriphClockCmd(RCC_APB1Periph_TIM6, ENABLE);
    RCC_APB1PeriphClockCmd(RCC_APB1Periph_PWR, ENABLE);

    RCC_AHB1PeriphClockCmd(RCC_AHB1Periph_DMA1, ENABLE);
    RCC_AHB1PeriphClockCmd(RCC_AHB1Periph_DMA2, ENABLE);

    /*
     * Enable the external low-speed oscillator for RTC.
     *
     * RTC uses LSE so time can remain stable independently from the main clock.
     */
    PWR_BackupAccessCmd(ENABLE);
    RCC_LSEConfig(RCC_LSE_ON);
    while (RCC_GetFlagStatus(RCC_FLAG_LSERDY) == RESET);
    RCC_RTCCLKConfig(RCC_RTCCLKSource_LSE);
}

/*
 * Initialize board-level drivers used by the application.
 *
 * Called from the init task after low-level clocks are ready.
 */
void board_init(void)
{
    tim_delay_init();
    console_init();

    printf("[SYS] Build Date: %s %s  **TEST-A3**\n", __DATE__, __TIME__);

    rtc_init();
    aht20_init();
    w25q128_init();
}

/*
 * Redirect printf output to USART1.
 *
 * Keil/newlib calls fputc for each character printed by printf.
 */
int fputc(int ch, FILE *f)
{
    (void)f;

    USART_SendData(USART1, (uint8_t)ch);
    while (USART_GetFlagStatus(USART1, USART_FLAG_TXE) == RESET);

    return ch;
}

/*
 * FreeRTOS assert hook.
 *
 * Interrupts are disabled so the system stops near the failing condition.
 */
void vAssertCalled(const char *file, int line)
{
    portDISABLE_INTERRUPTS();
    printf("Assert Called: %s(%d)\n", file, line);
}

/*
 * FreeRTOS stack overflow hook.
 *
 * Prints the task name before triggering configASSERT.
 */
void vApplicationStackOverflowHook(TaskHandle_t xTask, char *pcTaskName)
{
    (void)xTask;

    printf("Stack Overflowed: %s\n", pcTaskName);
    configASSERT(0);
}

/*
 * FreeRTOS malloc failure hook.
 *
 * Usually means heap_4.c has no free block large enough for the allocation.
 */
void vApplicationMallocFailedHook(void)
{
    printf("Malloc Failed\n");
    configASSERT(0);
}
