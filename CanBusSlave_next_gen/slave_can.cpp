#include "slave_can.h"

#include "driver/twai.h"
#include "freertos/FreeRTOS.h"
#include "slave_config.h"
#include <string.h>

static bool g_can_ok = false;

bool slave_can_init()
{
#if CAN_USE_NO_ACK_MODE
  twai_general_config_t g_config =
      TWAI_GENERAL_CONFIG_DEFAULT(CAN_TX_PIN, CAN_RX_PIN, TWAI_MODE_NO_ACK);
#else
  twai_general_config_t g_config =
      TWAI_GENERAL_CONFIG_DEFAULT(CAN_TX_PIN, CAN_RX_PIN, TWAI_MODE_NORMAL);
#endif

  twai_timing_config_t t_config = TWAI_TIMING_CONFIG_25KBITS();
  twai_filter_config_t f_config = TWAI_FILTER_CONFIG_ACCEPT_ALL();

  if (twai_driver_install(&g_config, &t_config, &f_config) != ESP_OK) {
    g_can_ok = false;
    SLAVE_LOG("TWAI install failed\n");
    return false;
  }

  if (twai_start() != ESP_OK) {
    twai_driver_uninstall();
    g_can_ok = false;
    SLAVE_LOG("TWAI start failed\n");
    return false;
  }

  g_can_ok = true;
  SLAVE_LOG("TWAI ready at 25 kbps, TX=GPIO%d RX=GPIO%d\n", CAN_TX_GPIO, CAN_RX_GPIO);
  return true;
}

bool slave_can_send(uint32_t id, const uint8_t *data, uint8_t len)
{
  if (!g_can_ok || !data || len > 8) return false;

  twai_message_t msg = {};
  msg.identifier = id;
  msg.extd = 0;
  msg.rtr = 0;
  msg.data_length_code = len;
  memcpy(msg.data, data, len);

  for (uint8_t attempt = 0; attempt <= CAN_TX_MAX_RETRIES; attempt++) {
    esp_err_t result = twai_transmit(&msg, pdMS_TO_TICKS(CAN_TX_TIMEOUT_MS));
    if (result == ESP_OK) return true;

    SLAVE_LOG("CAN TX failed id=0x%03lX err=%d attempt=%u/%u\n",
              (unsigned long)id,
              (int)result,
              (unsigned)(attempt + 1),
              (unsigned)(CAN_TX_MAX_RETRIES + 1));

    if (attempt < CAN_TX_MAX_RETRIES) {
      delay(CAN_TX_RETRY_GAP_MS);
    }
  }

  SLAVE_LOG("CAN TX dropped id=0x%03lX after %u attempts\n",
            (unsigned long)id,
            (unsigned)(CAN_TX_MAX_RETRIES + 1));
  return false;
}

bool slave_can_send_text(uint32_t id, const char *text)
{
  if (!text) return false;

  uint8_t len = (uint8_t)strlen(text);
  if (len > 8) {
    SLAVE_LOG("Text CAN payload too long for classic CAN: %s\n", text);
    return false;
  }

  return slave_can_send(id, (const uint8_t *)text, len);
}

bool slave_can_read(SlaveCanFrame &frame)
{
  if (!g_can_ok) return false;

  twai_message_t msg = {};
  if (twai_receive(&msg, 0) != ESP_OK) return false;

  frame.id = msg.identifier;
  frame.extended = msg.extd != 0;
  frame.dlc = msg.data_length_code;
  if (frame.dlc > 8) frame.dlc = 8;
  memcpy(frame.data, msg.data, frame.dlc);
  return true;
}
