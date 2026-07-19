#ifndef DRIVERS_H
#define DRIVERS_H

#include <Arduino.h>
#include <lvgl.h>

void drivers_init();
void lvgl_task_handler();
void backlight_set_brightness(uint8_t percent);  

#endif