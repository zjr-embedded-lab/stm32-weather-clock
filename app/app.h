#ifndef __APP_H__
#define __APP_H__

#define APP_VERSION "v1.0"

void app_init(void);
void app_suspend_ui(void);
void app_notify_city_changed(void); /* call after city_store_next() */

#endif /* __APP_H__ */
