#ifndef SLAVE_DEVICE_H
#define SLAVE_DEVICE_H

#include <Arduino.h>
#include "slave_config.h"

struct SlaveDeviceConfig {
  const char *name;
  int8_t outputPin;
  int8_t currentSensorPin;
  float maxCurrentA;
  bool defaultOn;
  float currentOffsetMv;
  float currentMvPerAmp;
  bool storedFault;
};

typedef void (*SlaveFaultCallback)(uint8_t deviceIndex);

void slave_device_init();
void slave_device_update_protection(SlaveFaultCallback faultCallback);

uint8_t slave_device_count();
bool slave_device_valid_index(uint8_t deviceIndex);
const char *slave_device_name(uint8_t deviceIndex);
bool slave_device_is_on(uint8_t deviceIndex);
bool slave_device_is_fault(uint8_t deviceIndex);
float slave_device_current_a(uint8_t deviceIndex);

bool slave_device_set_state(uint8_t deviceIndex, bool on);
bool slave_device_clear_fault(uint8_t deviceIndex);

#endif
