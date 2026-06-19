#include <stdint.h>
#include "stm32f4xx.h"

/* 由链接脚本提供 */
extern uint32_t _sdata, _edata, _sidata;  /* .data 段 */
extern uint32_t _sbss,  _ebss;            /* .bss 段  */
extern uint32_t _estack;                  /* 栈顶     */

/* Bootloader 入口 */
extern void bootloader_main(void);

/* 中断向量表（Bootloader 只需要这几个） */
void Reset_Handler(void);
void Default_Handler(void) { while(1); }
void NMI_Handler(void)       __attribute__((weak, alias("Default_Handler")));
void HardFault_Handler(void) __attribute__((weak, alias("Default_Handler")));

/* Use void* cast to avoid ARMCC V5 warning #1296 */
__attribute__((section(".isr_vector")))
const void * const g_vectors[] = {
    (void *)&_estack,
    (void *)Reset_Handler,
    (void *)NMI_Handler,
    (void *)HardFault_Handler,
};

void Reset_Handler(void)
{
    /* 复制 .data 段到 RAM */
    uint32_t *src = &_sidata;
    uint32_t *dst = &_sdata;
    while (dst < &_edata) *dst++ = *src++;

    /* 清零 .bss 段 */
    dst = &_sbss;
    while (dst < &_ebss) *dst++ = 0;

    /* 168MHz PLL 初始化（从外部 8MHz 晶振） */
    /* 先用默认 16MHz HSI，Bootloader 不需要高速运行 */
    SystemInit();

    bootloader_main();

    while (1);  /* 不应该到这里 */
}
