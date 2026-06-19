#include "lvgl.h"
#include "st7789.h"
#include "lv_port_disp.h"
#include "stdio.h" 

#define DISP_HOR_RES    LV_PORT_DISP_HOR_RES
#define DISP_VER_RES    LV_PORT_DISP_VER_RES
#define BUF_LINES       LV_PORT_DISP_BUF_LINES


static lv_color_t buf1[DISP_HOR_RES * BUF_LINES];
static lv_color_t buf2[DISP_HOR_RES * BUF_LINES];


static void disp_flush_cb(lv_display_t *display, const lv_area_t *area, uint8_t *px_map)
{
    
	  
    st7789_flush_area(area->x1, area->y1, area->x2, area->y2, px_map);

    lv_display_flush_ready(display);
}


void lv_port_disp_init(void)
{
    
    lv_display_t *disp = lv_display_create(DISP_HOR_RES, DISP_VER_RES);

    lv_display_set_flush_cb(disp, disp_flush_cb);
    lv_display_set_buffers(disp, buf1, buf2, sizeof(buf1), LV_DISPLAY_RENDER_MODE_PARTIAL);
}
