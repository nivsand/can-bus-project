#ifndef SLAVE_CAN_H
#define SLAVE_CAN_H

#include <Arduino.h>

struct SlaveCanFrame {
  uint32_t id;
  bool extended;
  uint8_t dlc;
  uint8_t data[8];
};

bool slave_can_init();
bool slave_can_send(uint32_t id, const uint8_t *data, uint8_t len);
bool slave_can_send_text(uint32_t id, const char *text);
bool slave_can_read(SlaveCanFrame &frame);

#endif
