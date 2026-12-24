#ifndef LV_PSRAM_ALLOC_H
#define LV_PSRAM_ALLOC_H

#include <stdlib.h>
#include <esp32-hal-psram.h>

static inline void *lv_knomi_malloc(size_t size) {
    void *p = ps_malloc(size);
    return p ? p : malloc(size);
}

static inline void *lv_knomi_realloc(void *ptr, size_t size) {
    void *p = ps_realloc(ptr, size);
    return p ? p : realloc(ptr, size);
}

#endif  // LV_PSRAM_ALLOC_H
