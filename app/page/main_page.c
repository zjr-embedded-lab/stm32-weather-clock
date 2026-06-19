

#include <stdint.h>
#include <stdbool.h>
#include <string.h>
#include <stdio.h>

#include "FreeRTOS.h"
#include "semphr.h"

#include "lvgl.h"
#include "rtc.h"
#include "page.h"
#include "image/image.h"


extern const lv_font_t lv_font_chinese_20;
LV_FONT_DECLARE(lv_font_montserrat_48);
LV_FONT_DECLARE(lv_font_montserrat_28);
LV_FONT_DECLARE(lv_font_montserrat_20);
LV_FONT_DECLARE(lv_font_montserrat_14);
LV_FONT_DECLARE(lv_font_source_han_sans_sc_16_cjk);


#define C_BG        0x0E121A   
#define C_DIVIDER   0x222C3C

#undef C_BG
#undef C_CARD
#undef C_TEXT
#undef C_DIM
#undef C_LABEL
#undef C_ACCENT
#define C_BG        0x05070B
#define C_CARD      0x080D14
#define C_CARD_2    0x0D1520
#define C_TEXT      0xF7FAFF
#define C_DIM       0xA9B1C0
#define C_LABEL     0xD6DCE6
#define C_ACCENT    0x6BD7FF
#define C_ORANGE    0xFF9F1C
#define C_GREEN     0x48D597
#define C_PURPLE    0x9B7CFF


#define D_SSID     (1u << 0)
#define D_TIME     (1u << 1)
#define D_DATE     (1u << 2)
#define D_INTEMP   (1u << 3)
#define D_INHUM    (1u << 4)
#define D_CITY     (1u << 5)
#define D_OUTTEMP  (1u << 6)
#define D_WEATHER  (1u << 7)


typedef struct
{
    SemaphoreHandle_t mutex;
    uint32_t          dirty;

    char              ssid[32];
    rtc_date_time_t   time;
    rtc_date_time_t   date;
    float             in_temp;
    float             in_hum;
    char              city[32];
    float             out_temp;
    int               weather_code;
} mp_state_t;

static mp_state_t s;            
static bool       g_created = false;   


static lv_obj_t *lbl_ssid;
static lv_obj_t *lbl_top_temp;
static lv_obj_t *lbl_time;
static lv_obj_t *lbl_sec;
static lv_obj_t *lbl_date;
static lv_obj_t *lbl_weekday;
static lv_obj_t *lbl_in_temp;
static lv_obj_t *lbl_in_hum;
static lv_obj_t *lbl_heap;
static lv_obj_t *lbl_city;
static lv_obj_t *lbl_cond;
static lv_obj_t *lbl_out_temp;
static lv_obj_t *lbl_status;
static lv_obj_t *img_weather;
static lv_obj_t *img_metric_temp;
static lv_obj_t *img_metric_hum;
static lv_obj_t *img_metric_heap;

static lv_image_dsc_t weather_img_dsc;
static lv_image_dsc_t bg_img_dsc;
static lv_image_dsc_t metric_temp_dsc;
static lv_image_dsc_t metric_hum_dsc;
static lv_image_dsc_t metric_heap_dsc;


static inline void lock(void)   { if (s.mutex) xSemaphoreTake(s.mutex, portMAX_DELAY); }
static inline void unlock(void) { if (s.mutex) xSemaphoreGive(s.mutex); }

static const char *weather_code_text(int code)
{
    if (code == 0 || code == 2 || code == 38) return "\xE6\x99\xB4";                     /* Qing */
    if (code == 1 || code == 3)               return "\xE5\xA4\x9A\xE4\xBA\x91";         /* Duo yun */
    if (code == 4 || code == 9)               return "\xE9\x98\xB4\xE5\xA4\xA9";         /* Yin tian */
	if (code == 30) 						  return "\xE9\x9B\xBE";					/* Wu */
    if (code >= 5 && code <= 8)               return "\xE5\xA4\x9A\xE4\xBA\x91";         /* Duo yun */
    if (code == 11 || code == 12)             return "\xE9\x9B\xB7\xE9\x98\xB5\xE9\x9B\xA8"; /* Lei zhen yu */
    if (code >= 10 && code <= 19)             return "\xE4\xB8\xAD\xE9\x9B\xA8";         /* Zhong yu */
    if (code >= 20 && code <= 25)             return "\xE4\xB8\xAD\xE9\x9B\xAA";         /* Zhong xue */
    return "--";
}

static const image_t *weather_code_image(int code)
{
    if (code == 0 || code == 2 || code == 38) return &weather_qing;
    if (code == 1 || code == 3)               return &weather_qing;
    if (code == 4 || code == 9)               return &weather_yintian;
	if (code == 30) 						  return &weather_yintian;
    if (code >= 5 && code <= 8)               return &weather_duoyun;
    if (code == 11 || code == 12)             return &weather_leiyu;
    if (code >= 10 && code <= 19)             return &weather_zhongyu;
    if (code >= 20 && code <= 25)             return &weather_xue;
    return &weather_na;
}

static void weather_image_set(const image_t *image)
{
    if (image == NULL || img_weather == NULL) return;

    weather_img_dsc.header.magic = LV_IMAGE_HEADER_MAGIC;
    weather_img_dsc.header.cf = LV_COLOR_FORMAT_RGB565;
    weather_img_dsc.header.flags = 0;
    weather_img_dsc.header.w = image->width;
    weather_img_dsc.header.h = image->height;
    weather_img_dsc.header.stride = image->width * 2;
    weather_img_dsc.header.reserved_2 = 0;
    weather_img_dsc.data_size = image->width * image->height * 2;
    weather_img_dsc.data = image->data;
    weather_img_dsc.reserved = NULL;
    weather_img_dsc.reserved_2 = NULL;

    lv_image_set_src(img_weather, &weather_img_dsc);
}

static void image_set(lv_obj_t *obj, lv_image_dsc_t *dsc, const image_t *image)
{
    if (obj == NULL || dsc == NULL || image == NULL) return;

    dsc->header.magic = LV_IMAGE_HEADER_MAGIC;
    dsc->header.cf = LV_COLOR_FORMAT_RGB565;
    dsc->header.flags = 0;
    dsc->header.w = image->width;
    dsc->header.h = image->height;
    dsc->header.stride = image->width * 2;
    dsc->data_size = image->width * image->height * 2;
    dsc->data = image->data;
    dsc->reserved = NULL;
    dsc->reserved_2 = NULL;

    lv_image_set_src(obj, dsc);
}

static const char *weekday_text(uint8_t wd)
{
    switch (wd)
    {
    case 1:  return "\xE6\x98\x9F\xE6\x9C\x9F\xE4\xB8\x80"; 
    case 2:  return "\xE6\x98\x9F\xE6\x9C\x9F\xE4\xBA\x8C"; 
    case 3:  return "\xE6\x98\x9F\xE6\x9C\x9F\xE4\xB8\x89"; 
    case 4:  return "\xE6\x98\x9F\xE6\x9C\x9F\xE5\x9B\x9B"; 
    case 5:  return "\xE6\x98\x9F\xE6\x9C\x9F\xE4\xBA\x94"; 
    case 6:  return "\xE6\x98\x9F\xE6\x9C\x9F\xE5\x85\xAD"; 
    default: return "\xE6\x98\x9F\xE6\x9C\x9F\xE6\x97\xA5";
    }
}

static const char *weekday_short_text(uint8_t wd)
{
    switch (wd)
    {
    case 1:  return "\xE5\x91\xA8\xE4\xB8\x80";
    case 2:  return "\xE5\x91\xA8\xE4\xBA\x8C";
    case 3:  return "\xE5\x91\xA8\xE4\xB8\x89";
    case 4:  return "\xE5\x91\xA8\xE5\x9B\x9B";
    case 5:  return "\xE5\x91\xA8\xE4\xBA\x94";
    case 6:  return "\xE5\x91\xA8\xE5\x85\xAD";
    default: return "\xE5\x91\xA8\xE5\xA4\xA9";
    }
}


void main_page_state_init(void)
{
    memset(&s, 0, sizeof(s));
    s.mutex = xSemaphoreCreateMutex();
    configASSERT(s.mutex);

    
    strncpy(s.ssid, "--", sizeof(s.ssid) - 1);
    strncpy(s.city, "--", sizeof(s.city) - 1);
    s.in_temp = s.in_hum = s.out_temp = 999.9f;
    s.weather_code = -1;
    s.dirty = 0xFFFFFFFFu;   
}


static lv_obj_t *make_label(lv_obj_t *parent, const lv_font_t *font,
                            uint32_t color, lv_align_t align, int x, int y)
{
    lv_obj_t *l = lv_label_create(parent);
    lv_obj_set_style_text_font(l, font, 0);
    lv_obj_set_style_text_color(l, lv_color_hex(color), 0);
    lv_obj_align(l, align, x, y);
    return l;
}

static lv_obj_t *make_card(lv_obj_t *parent, int x, int y, int w, int h)
{
    lv_obj_t *c = lv_obj_create(parent);
    lv_obj_set_size(c, w, h);
    lv_obj_set_pos(c, x, y);
    lv_obj_set_style_bg_color(c, lv_color_hex(C_CARD), 0);
    lv_obj_set_style_bg_opa(c, LV_OPA_60, 0);
    lv_obj_set_style_border_width(c, 1, 0);
    lv_obj_set_style_border_color(c, lv_color_hex(0x3A4352), 0);
    lv_obj_set_style_border_opa(c, LV_OPA_40, 0);
    lv_obj_set_style_radius(c, 14, 0);
    lv_obj_set_style_pad_all(c, 0, 0);
    lv_obj_remove_flag(c, LV_OBJ_FLAG_SCROLLABLE);
    return c;
}

static void style_label_pill(lv_obj_t *l, uint32_t bg, uint32_t fg)
{
    lv_obj_set_style_bg_color(l, lv_color_hex(bg), 0);
    lv_obj_set_style_bg_opa(l, LV_OPA_COVER, 0);
    lv_obj_set_style_text_color(l, lv_color_hex(fg), 0);
    lv_obj_set_style_radius(l, 5, 0);
    lv_obj_set_style_pad_left(l, 6, 0);
    lv_obj_set_style_pad_right(l, 6, 0);
    lv_obj_set_style_pad_top(l, 2, 0);
    lv_obj_set_style_pad_bottom(l, 2, 0);
}

static lv_obj_t *make_metric_capsule(lv_obj_t *parent, int x, int y, int w,
                                     uint32_t tag_bg, uint32_t tag_fg,
                                     const char *tag_text, lv_obj_t **value_label)
{
    (void)tag_bg;
    (void)tag_fg;
    (void)tag_text;

    lv_obj_t *card = make_card(parent, x, y, w, 60);
    lv_obj_set_style_bg_color(card, lv_color_hex(C_CARD_2), 0);
    lv_obj_set_style_bg_opa(card, LV_OPA_50, 0);
    lv_obj_set_style_radius(card, 12, 0);

    *value_label = make_label(card, &lv_font_montserrat_20, C_TEXT, LV_ALIGN_BOTTOM_MID, 0, -4);
    lv_label_set_text(*value_label, "--");
    return card;
}


void main_page_create(void)
{
    lv_obj_t *scr = lv_screen_active();
    lv_obj_set_style_bg_color(scr, lv_color_hex(C_BG), 0);
    lv_obj_set_style_bg_opa(scr, LV_OPA_COVER, 0);
    lv_obj_remove_flag(scr, LV_OBJ_FLAG_SCROLLABLE);
	
    bg_img_dsc.header.magic = LV_IMAGE_HEADER_MAGIC;
    bg_img_dsc.header.cf = LV_COLOR_FORMAT_RGB565;
    bg_img_dsc.header.flags = 0;
    bg_img_dsc.header.w = bg_watch.width;
    bg_img_dsc.header.h = bg_watch.height;
    bg_img_dsc.header.stride = bg_watch.width * 2;
    bg_img_dsc.data_size = bg_watch.width * bg_watch.height * 2;
    bg_img_dsc.data = bg_watch.data;
    bg_img_dsc.reserved = NULL;
    bg_img_dsc.reserved_2 = NULL;
	
	lv_obj_t *bg = lv_image_create(scr);
    lv_image_set_src(bg, &bg_img_dsc);
    lv_obj_align(bg, LV_ALIGN_CENTER, 0, 0);
    lv_obj_move_background(bg);
	
   
    lbl_ssid = make_label(scr, &lv_font_montserrat_14, C_DIM, LV_ALIGN_TOP_LEFT, 12, 8);
    lv_label_set_text(lbl_ssid, LV_SYMBOL_WIFI "  --");
    lbl_top_temp = make_label(scr, &lv_font_montserrat_14, C_TEXT, LV_ALIGN_TOP_RIGHT, -12, 8);
    lv_label_set_text(lbl_top_temp, "");
    lv_obj_add_flag(lbl_top_temp, LV_OBJ_FLAG_HIDDEN);

    lbl_time = make_label(scr, &lv_font_montserrat_48, C_TEXT, LV_ALIGN_TOP_LEFT, 12, 34);
    lv_label_set_text(lbl_time, "--:--");
    lbl_sec = make_label(scr, &lv_font_montserrat_28, C_ORANGE, LV_ALIGN_TOP_LEFT, 154, 54);
    lv_label_set_text(lbl_sec, ":--");
    lv_obj_align_to(lbl_sec, lbl_time, LV_ALIGN_OUT_RIGHT_MID, 2, 6);

    lbl_date = make_label(scr, &lv_font_source_han_sans_sc_16_cjk, C_TEXT, LV_ALIGN_TOP_LEFT, 14, 94);
    style_label_pill(lbl_date, C_CARD_2, C_TEXT);
    lv_obj_set_style_bg_opa(lbl_date, LV_OPA_50, 0);
    lv_label_set_text(lbl_date, "--\xE6\x9C\x88--\xE6\x97\xA5  --");
    lbl_weekday = lbl_date;

    
    lv_obj_t *card_o_new = make_card(scr, 14, 128, 212, 64);
    lv_obj_set_style_bg_color(card_o_new, lv_color_hex(C_CARD_2), 0);
    lv_obj_set_style_bg_opa(card_o_new, LV_OPA_50, 0);
    img_weather = lv_image_create(card_o_new);
    lv_obj_align(img_weather, LV_ALIGN_LEFT_MID, 8, 0);
    weather_image_set(&weather_na);

    lbl_city = make_label(card_o_new, &lv_font_chinese_20, C_TEXT, LV_ALIGN_TOP_LEFT, 66, 4);
    lv_obj_set_style_transform_scale(lbl_city, 300, 0);
    lv_label_set_text(lbl_city, "--");
    lbl_cond = make_label(card_o_new, &lv_font_chinese_20, C_DIM, LV_ALIGN_TOP_LEFT, 66, 38);
    lv_label_set_text(lbl_cond, "--");
    lbl_out_temp = make_label(card_o_new, &lv_font_montserrat_28, C_ORANGE, LV_ALIGN_RIGHT_MID, -10, -1);
    lv_label_set_text(lbl_out_temp, "--");

    
    lv_obj_t *card_temp = make_metric_capsule(scr, 12, 210, 68, C_ACCENT, C_BG,
                    "\xE5\xAE\xA4\xE6\xB8\xA9", &lbl_in_temp);

	lv_obj_t *card_hum = make_metric_capsule(scr, 86, 210, 68, C_ORANGE, C_BG,
                    "\xE6\xB9\xBF\xE5\xBA\xA6", &lbl_in_hum);

	lv_obj_t *card_heap = make_metric_capsule(scr, 160, 210, 68, C_PURPLE, C_TEXT,
                    "heap", &lbl_heap);
	img_metric_temp = lv_image_create(card_temp);
	lv_obj_align(img_metric_temp, LV_ALIGN_TOP_MID, 0, 3);
	image_set(img_metric_temp, &metric_temp_dsc, &metric_temp);

	img_metric_hum = lv_image_create(card_hum);
	lv_obj_align(img_metric_hum, LV_ALIGN_TOP_MID, 0, 3);
	image_set(img_metric_hum, &metric_hum_dsc, &metric_hum);

	img_metric_heap = lv_image_create(card_heap);
	lv_obj_align(img_metric_heap, LV_ALIGN_TOP_MID, 0, 3);
	image_set(img_metric_heap, &metric_heap_dsc, &metric_heap);
    lv_obj_t *status = make_card(scr, 42, 284, 156, 24);
	lv_obj_set_style_bg_color(status, lv_color_hex(0x0C1119), 0);
	lv_obj_set_style_bg_opa(status, LV_OPA_40, 0);
	lv_obj_set_style_radius(status, 10, 0);

	lbl_status = make_label(status, &lv_font_montserrat_14, C_DIM, LV_ALIGN_CENTER, 0, 0);
	lv_label_set_text(lbl_status, "RUNNING  OK");

    g_created = true;
}

void main_page_apply_updates(void)
{
    if (!g_created) return;

    mp_state_t snap;
    uint32_t   dirty;

    lock();
    dirty = s.dirty;
    if (dirty == 0) { unlock(); return; }
    memcpy(&snap, &s, sizeof(snap));
    s.dirty = 0;
    unlock();

    char buf[40];

    if (dirty & D_SSID)
    {
        snprintf(buf, sizeof(buf), LV_SYMBOL_WIFI "  %s", snap.ssid);
        lv_label_set_text(lbl_ssid, buf);
    }

    if (dirty & D_TIME)
    {
        char colon = (snap.time.second % 2 == 0) ? ':' : ' ';
        snprintf(buf, sizeof(buf), "%02u%c%02u", snap.time.hour, colon, snap.time.minute);
        lv_label_set_text(lbl_time, buf);
        lv_obj_update_layout(lbl_time);
        lv_obj_align_to(lbl_sec, lbl_time, LV_ALIGN_OUT_RIGHT_MID, 2, 6);
        snprintf(buf, sizeof(buf), "%c%02u", colon, snap.time.second);
        lv_label_set_text(lbl_sec, buf);
        snprintf(buf, sizeof(buf), "%luK", (unsigned long)(xPortGetFreeHeapSize() / 1024u));
        lv_label_set_text(lbl_heap, buf);
        lv_label_set_text(lbl_status, "RUNNING  OK");
    }

    if (dirty & D_DATE)
    {
        snprintf(buf, sizeof(buf), "%02u\xE6\x9C\x88%02u\xE6\x97\xA5  %s",
                 snap.date.month, snap.date.day, weekday_short_text(snap.date.weekday));
        lv_label_set_text(lbl_date, buf);
    }

    if (dirty & D_INTEMP)
    {
        if (snap.in_temp > -10.0f && snap.in_temp <= 99.9f)
            snprintf(buf, sizeof(buf), "%.0f" "\xC2\xB0" "C", snap.in_temp);
        else
            snprintf(buf, sizeof(buf), "--" "\xC2\xB0" "C");
        lv_label_set_text(lbl_in_temp, buf);
    }

    if (dirty & D_INHUM)
    {
        if (snap.in_hum > 0.0f && snap.in_hum <= 99.99f)
            snprintf(buf, sizeof(buf), "%.0f %%", snap.in_hum);
        else
            snprintf(buf, sizeof(buf), "-- %%");
        lv_label_set_text(lbl_in_hum, buf);
    }

    if (dirty & D_CITY)
        lv_label_set_text(lbl_city, snap.city);

    if (dirty & D_WEATHER)
    {
        lv_label_set_text(lbl_cond, weather_code_text(snap.weather_code));
        weather_image_set(weather_code_image(snap.weather_code));
    }

    if (dirty & D_OUTTEMP)
    {
        if (snap.out_temp > -50.0f && snap.out_temp <= 99.9f)
            snprintf(buf, sizeof(buf), "%.0f" "\xC2\xB0" "C", snap.out_temp);
        else
            snprintf(buf, sizeof(buf), "--");
        lv_label_set_text(lbl_out_temp, buf);
    }
}


void main_page_display(void)
{
    
    lock();
    s.dirty = 0xFFFFFFFFu;
    unlock();
}

void main_page_redraw_wifi_ssid(const char *ssid)
{
    lock();
    strncpy(s.ssid, ssid ? ssid : "--", sizeof(s.ssid) - 1);
    s.ssid[sizeof(s.ssid) - 1] = '\0';
    s.dirty |= D_SSID;
    unlock();
}

void main_page_redraw_time(rtc_date_time_t *time)
{
    lock();
    s.time = *time;
    s.dirty |= D_TIME;
    unlock();
}

void main_page_redraw_date(rtc_date_time_t *date)
{
    lock();
    s.date = *date;
    s.dirty |= D_DATE;
    unlock();
}

void main_page_redraw_inner_temperature(float temperature)
{
    lock();
    s.in_temp = temperature;
    s.dirty |= D_INTEMP;
    unlock();
}

void main_page_redraw_inner_humidity(float humidity)
{
    lock();
    s.in_hum = humidity;
    s.dirty |= D_INHUM;
    unlock();
}

void main_page_redraw_outdoor_city(const char *city)
{
    lock();
    strncpy(s.city, city ? city : "--", sizeof(s.city) - 1);
    s.city[sizeof(s.city) - 1] = '\0';
    s.dirty |= D_CITY;
    unlock();
}

void main_page_redraw_outdoor_temperature(float temperature)
{
    lock();
    s.out_temp = temperature;
    s.dirty |= D_OUTTEMP;
    unlock();
}

void main_page_redraw_outdoor_weather_icon(const int code)
{
    lock();
    s.weather_code = code;
    s.dirty |= D_WEATHER;
    unlock();
}

