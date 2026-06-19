#ifndef __WIFI_H__
#define __WIFI_H__

#include <stdio.h>
#include <stdint.h>
/* APP_VERSION is defined in app.h, removed duplicate here */


typedef struct {
	uint32_t magic;
	char ssid[33];
	char password[65];
}wifi_config_t;

void wifi_init(void);
void wifi_wait_connect(const char *ssid, const char *password);
void wifi_connect_best(void);   /* scan + pick best saved WiFi + connect */
void wifi_check_key_events(void);
void wifi_reconnect_check(void); /* call every ~15s from timer */ /* call every ~200ms to detect PA0 short/long press */
const char* wifi_get_ssid(void);

#endif /* __WIFI_H__ */
