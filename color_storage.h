#ifndef COLOR_STORAGE_H
#define COLOR_STORAGE_H

#include <stdbool.h>
#include <stdint.h>

#include "color.h"

#define COLOR_STORAGE_MAX_COLORS  10
#define COLOR_STORAGE_NAME_SIZE   16

bool color_storage_add(const char * p_name, hsv_t hsv);
bool color_storage_remove(const char * p_name);
bool color_storage_find(const char * p_name, hsv_t * p_hsv);
uint8_t color_storage_count(void);
bool color_storage_get(uint8_t index, char * p_name, size_t name_size, hsv_t * p_hsv);
void color_storage_erase(void);

#endif
