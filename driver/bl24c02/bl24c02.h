#ifndef __BL24C02_H
#define __BL24C02_H
#include <stdint.h>

void bl24c02_init(void);
void bl24c02_write(uint16_t addr, uint8_t *data, uint16_t len);
void bl24c02_read(uint16_t addr, uint8_t *data, uint16_t len);


#endif /* __BL24C502_H */
