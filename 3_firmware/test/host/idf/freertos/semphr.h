#pragma once
typedef void *SemaphoreHandle_t;
#define portMAX_DELAY 0
SemaphoreHandle_t xSemaphoreCreateMutex(void);
void xSemaphoreTake(SemaphoreHandle_t m, int64_t ms);
void xSemaphoreGive(SemaphoreHandle_t m);
