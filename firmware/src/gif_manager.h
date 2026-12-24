#ifndef GIF_MANAGER_H
#define GIF_MANAGER_H

#include <lvgl.h>
#include <stddef.h>
#include <stdint.h>

// Initializes LittleFS on the 6.875 MB "spiffs" partition (formats on first boot if needed).
bool gif_manager_init();
bool gif_manager_ready();
bool gif_manager_is_uploading();
void gif_manager_upload_progress(uint32_t &done, uint32_t &total, char *slot_out, size_t slot_out_size);
void gif_manager_storage_stats(uint32_t &used_kb, uint32_t &total_kb, uint16_t &file_count);

// Returns true if `/gifs/<slot>.gif` exists on flash (pure RAM cache lookup, zero flash I/O).
bool gif_manager_has_slot(const char *slot);
void gif_manager_refresh_cache();

// Loads `/gifs/<slot>.gif` into OPI PSRAM (reusing current buffer if already loaded).
// Returns pointer to a valid `lv_img_dsc_t` for `lv_gif_set_src()`, or nullptr if absent/error.
const lv_img_dsc_t *gif_manager_load_slot(const char *slot);

// Releases the currently loaded PSRAM GIF buffer (call before replacing active slot or hiding GIF).
void gif_manager_unload();

// Currently loaded slot name, or "" if none.
const char *gif_manager_loaded_slot();

// Monotonic revision incremented whenever a GIF file is installed or deleted (signals UI reload).
uint32_t gif_manager_revision();

// Handles a validated `@K1G,<json>` management command and writes a framed `@K1GR,...*XXXX\n` reply.
void gif_manager_handle_command(const char *json_str, char *reply_out, size_t reply_out_size);

#endif  // GIF_MANAGER_H
