/* host shim */
#ifndef HOST_ESP_SYSTEM_H
#define HOST_ESP_SYSTEM_H
#include <stdlib.h>
static inline void esp_restart (void) { exit (0); }
#endif
