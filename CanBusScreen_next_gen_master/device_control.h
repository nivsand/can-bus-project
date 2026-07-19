#ifndef DEVICE_CONTROL_H
#define DEVICE_CONTROL_H

#include <Arduino.h>

float device_control_read_current(uint8_t idx);

void device_control_init();
void device_control_toggle(uint8_t idx);
bool device_control_get_state(uint8_t idx);

void device_control_protect_update(uint8_t idx, float current);
bool device_control_is_fault(uint8_t idx);
void device_control_clear_fault(uint8_t idx);

// פונקציה שה-UI קורא עליה
void ui_on_device_clicked(uint8_t idx);

#endif