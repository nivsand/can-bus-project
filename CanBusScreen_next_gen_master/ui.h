#ifndef UI_H
#define UI_H

#include <Arduino.h>
#include <lvgl.h>

void ui_create_screen();
void ui_refresh_slave_pages();

// In-place label update for a single name field, used when a NAME_CHUNK
// transfer completes. Does not touch page structure, so it is safe to call
// mid-discovery without racing a full teardown/rebuild.
void ui_update_slave_name(uint8_t slaveId);
void ui_update_device_name(uint8_t slaveId, uint8_t deviceIndex);

uint8_t ui_get_page();
void ui_set_device_fault(uint8_t idx, bool fault);

void ui_set_device_state(uint8_t idx, float current, bool on);

#endif
