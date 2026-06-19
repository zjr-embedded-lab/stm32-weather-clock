#ifndef __IMAGE_H__
#define __IMAGE_H__

#include <stdint.h>

typedef struct
{
    uint16_t width;
    uint16_t height;
    const uint8_t *data;
} image_t;

extern const image_t bg_watch;
extern const image_t weather_qing;
extern const image_t weather_duoyun;
extern const image_t weather_yintian;
extern const image_t weather_xiaoyu;
extern const image_t weather_zhongyu;
extern const image_t weather_leiyu;
extern const image_t weather_xue;
extern const image_t weather_na;

extern const image_t metric_temp;
extern const image_t metric_hum;
extern const image_t metric_heap;

#endif /* __IMAGE_H__ */
