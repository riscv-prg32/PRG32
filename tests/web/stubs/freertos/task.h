#pragma once
#include <stdint.h>
typedef void *TaskHandle_t;
#define pdPASS 1
int xTaskCreate(void (*fn)(void *), const char *name, uint32_t stack, void *arg, int priority, TaskHandle_t *out);
void vTaskDelete(TaskHandle_t task);
