/* host shim: enough FreeRTOS for scpt.c on the build machine */
#ifndef HOST_FREERTOS_H
#define HOST_FREERTOS_H
#include <unistd.h>
#define portTICK_PERIOD_MS 1
static inline void vTaskDelay (unsigned ticks) { usleep (ticks * 1000); }
#endif
