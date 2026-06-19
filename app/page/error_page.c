#include <stdio.h>
#include "page.h"

/*
 * Error display is currently log-only.
 *
 * The old manual drawing path was removed during the LVGL migration, so this
 * function intentionally avoids touching LVGL from WiFi/task context.
 */
void error_page_display(const char *msg)
{
    printf("[ERROR PAGE] %s\n", msg ? msg : "(null)");
}
