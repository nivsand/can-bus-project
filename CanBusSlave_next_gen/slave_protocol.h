#ifndef SLAVE_PROTOCOL_H
#define SLAVE_PROTOCOL_H

#include <Arduino.h>

void slave_protocol_init();
void slave_protocol_process_can();
void slave_protocol_update();
void slave_protocol_send_fault_report(uint8_t deviceIndex);

#endif
