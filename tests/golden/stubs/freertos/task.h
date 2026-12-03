#pragma once
typedef void *TaskHandle_t;
#define pdMS_TO_TICKS(ms) (ms)
static inline void vTaskDelay(unsigned t) { (void)t; }

/* Declared only: a harness that needs it implements it. */
TaskHandle_t xTaskGetCurrentTaskHandle(void);
