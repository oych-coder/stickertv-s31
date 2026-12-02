#pragma once

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef int BaseType_t;
typedef uint32_t TickType_t;

#define pdFALSE         ((BaseType_t)0)
#define pdTRUE          ((BaseType_t)1)
#define pdPASS          pdTRUE
#define portMAX_DELAY   ((TickType_t)0xFFFFFFFFUL)

#ifdef __cplusplus
}
#endif
