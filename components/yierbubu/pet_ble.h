#pragma once
#include <stdbool.h>
#include <stddef.h>
#ifdef __cplusplus
extern "C" {
#endif
bool pet_ble_start(void);
bool pet_ble_receive(char *line, size_t capacity);
bool pet_ble_connected(void);
void pet_ble_notify(const char *line);
#ifdef __cplusplus
}
#endif
