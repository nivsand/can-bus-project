#include <Arduino.h>

#include "slave_can.h"
#include "slave_config.h"
#include "slave_device.h"
#include "slave_protocol.h"

void setup()
{
  Serial.begin(115200);
  delay(300);

  SLAVE_LOG("\n%s boot\n", SLAVE_NAME);
  SLAVE_LOG("SLAVE_ID=%u SLAVE_NAME=%s DEVICE_COUNT=%u\n",
            SLAVE_ID,
            SLAVE_NAME,
            DEVICE_COUNT);

  slave_device_init();
  slave_can_init();
  slave_protocol_init();
}

void loop()
{
  slave_protocol_process_can();
  slave_device_update_protection(slave_protocol_send_fault_report);
  slave_protocol_update();

  if (LOOP_IDLE_DELAY_MS > 0) {
    delay(LOOP_IDLE_DELAY_MS);
  }
}
