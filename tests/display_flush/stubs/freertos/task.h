#pragma once
#include "freertos/FreeRTOS.h"
typedef void *TaskHandle_t;
#define tskNO_AFFINITY 0x7fffffff
TaskHandle_t xTaskGetCurrentTaskHandle(void);
BaseType_t xTaskCreatePinnedToCore(void (*task)(void *), const char *name, uint32_t stack,
                       void *arg, unsigned priority, TaskHandle_t *handle, int core);
uint32_t ulTaskNotifyTake(BaseType_t clear, TickType_t ticks);
BaseType_t xTaskNotifyGive(TaskHandle_t task);
static inline void vTaskDelay(TickType_t ticks) { (void)ticks; }
