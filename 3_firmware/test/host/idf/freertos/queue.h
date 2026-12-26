#pragma once
#include "idf.h"
typedef void *QueueHandle_t;
QueueHandle_t xQueueCreate(int len, size_t item);
void xQueueOverwrite(QueueHandle_t q, const void *item);
int xQueueReceive(QueueHandle_t q, void *item, int64_t ms);
