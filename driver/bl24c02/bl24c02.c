#include "bl24c02.h"
#include <stdbool.h>
#include <stdint.h>
#include "FreeRTOS.h"
#include "task.h"
#include "stm32f4xx.h"
#include "tim_delay.h"

#define EEPROM_PAGE_SIZE    8    
void bl24c02_init(void)
{
	I2C_InitTypeDef I2C_InitStruct;
    I2C_StructInit(&I2C_InitStruct);
	
    I2C_InitStruct.I2C_Ack = I2C_Ack_Enable;
    I2C_InitStruct.I2C_AcknowledgedAddress = I2C_AcknowledgedAddress_7bit;
    I2C_InitStruct.I2C_ClockSpeed = 100ul * 1000ul;
    I2C_InitStruct.I2C_DutyCycle = I2C_DutyCycle_2;
    I2C_InitStruct.I2C_Mode = I2C_Mode_I2C;
    I2C_InitStruct.I2C_OwnAddress1 = 0x00;
    I2C_Init(I2C1, &I2C_InitStruct);

    GPIO_InitTypeDef GPIO_InitStruct;
    GPIO_StructInit(&GPIO_InitStruct);
    GPIO_InitStruct.GPIO_Mode = GPIO_Mode_AF;
    GPIO_InitStruct.GPIO_OType = GPIO_OType_OD;
    GPIO_InitStruct.GPIO_PuPd = GPIO_PuPd_NOPULL;
    GPIO_InitStruct.GPIO_Speed = GPIO_High_Speed;
    GPIO_InitStruct.GPIO_Pin = GPIO_Pin_8 | GPIO_Pin_9;
    GPIO_Init(GPIOB, &GPIO_InitStruct);
    GPIO_PinAFConfig(GPIOB, GPIO_PinSource8, GPIO_AF_I2C1);
    GPIO_PinAFConfig(GPIOB, GPIO_PinSource9, GPIO_AF_I2C1);
	
	I2C_Cmd(I2C1, ENABLE);
}


void bl24c02_write(uint16_t addr, uint8_t *data, uint16_t len)
{
	uint16_t offset = 0;
	
	while (offset < len)
    {
        uint16_t cur_addr = addr + offset;
        
        uint16_t page_remain = EEPROM_PAGE_SIZE - (cur_addr % EEPROM_PAGE_SIZE);
        uint16_t chunk = (len - offset < page_remain) ? (len - offset) : page_remain;
        
        I2C_GenerateSTART(I2C1, ENABLE);
        while(I2C_CheckEvent(I2C1, I2C_EVENT_MASTER_MODE_SELECT) != SUCCESS);
        
        I2C_Send7bitAddress(I2C1, (0x50 << 1 | 0), I2C_Direction_Transmitter);
        while(I2C_CheckEvent(I2C1, I2C_EVENT_MASTER_TRANSMITTER_MODE_SELECTED) != SUCCESS);
        
        
        I2C_SendData(I2C1, (uint8_t)cur_addr);
        while(I2C_CheckEvent(I2C1, I2C_EVENT_MASTER_BYTE_TRANSMITTED) != SUCCESS);
        
        for (uint16_t i = 0; i < chunk; i++)
        {
            I2C_SendData(I2C1, data[offset + i]);
            while(I2C_CheckEvent(I2C1, I2C_EVENT_MASTER_BYTE_TRANSMITTED) != SUCCESS);
        }
        
        I2C_GenerateSTOP(I2C1, ENABLE);
        
        
        vTaskDelay(pdMS_TO_TICKS(10));
        
        offset += chunk;
    }
	
}


void bl24c02_read(uint16_t addr, uint8_t *data, uint16_t len)
{

    I2C_GenerateSTART(I2C1, ENABLE);
    while(I2C_CheckEvent(I2C1, I2C_EVENT_MASTER_MODE_SELECT) != SUCCESS);
    
    I2C_Send7bitAddress(I2C1, (0x50 << 1 | 0), I2C_Direction_Transmitter);
    while(I2C_CheckEvent(I2C1, I2C_EVENT_MASTER_TRANSMITTER_MODE_SELECTED) != SUCCESS);
    
    
    I2C_SendData(I2C1, (uint8_t)addr);
    while(I2C_CheckEvent(I2C1, I2C_EVENT_MASTER_BYTE_TRANSMITTED) != SUCCESS);
    
    I2C_GenerateSTART(I2C1, ENABLE);
    while(I2C_CheckEvent(I2C1, I2C_EVENT_MASTER_MODE_SELECT) != SUCCESS);
    
    I2C_Send7bitAddress(I2C1, (0x50 << 1 | 1), I2C_Direction_Receiver);
    while(I2C_CheckEvent(I2C1, I2C_EVENT_MASTER_RECEIVER_MODE_SELECTED) != SUCCESS);
    
    for (uint16_t i = 0; i < len; i++)
    {
        if (i == len - 1)
            I2C_AcknowledgeConfig(I2C1, DISABLE);
        while(I2C_CheckEvent(I2C1, I2C_EVENT_MASTER_BYTE_RECEIVED) != SUCCESS);
        data[i] = I2C_ReceiveData(I2C1);
    }
    I2C_GenerateSTOP(I2C1, ENABLE);
    I2C_AcknowledgeConfig(I2C1, ENABLE);

}
