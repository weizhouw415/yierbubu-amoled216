#pragma once
#include <stddef.h>
#include <stdint.h>
typedef int esp_err_t;
typedef int esp_partition_mmap_handle_t;
typedef int esp_partition_subtype_t;
struct esp_partition_t { size_t size; };
constexpr int ESP_OK = 0;
constexpr int ESP_PARTITION_TYPE_DATA = 1;
constexpr int ESP_PARTITION_MMAP_DATA = 0;
const esp_partition_t *esp_partition_find_first(int type, esp_partition_subtype_t subtype, const char *label);
esp_err_t esp_partition_mmap(const esp_partition_t *partition, size_t offset, size_t size, int memory,
                             const void **out_ptr, esp_partition_mmap_handle_t *out_handle);
