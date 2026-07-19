#include "ui.h"

#include <Arduino.h>
#include <lvgl.h>
#include <string.h>

#include "can_bus.h"
#include "master_model.h"

extern void ui_on_device_clicked(uint8_t idx);
extern void backlight_set_brightness(uint8_t percent);

static const lv_coord_t UI_SCREEN_W = 480;
static const lv_coord_t UI_SCREEN_H = 320;
static const lv_coord_t UI_PAGE_PAD = 6;
static const lv_coord_t UI_CARD_PAD = 8;
static const lv_coord_t UI_CARD_RADIUS = 14;
static const lv_coord_t UI_NAV_W = 44;
static const lv_coord_t UI_NAV_H = 34;
static const lv_coord_t UI_NAV_MARGIN = 6;
static const lv_coord_t UI_SLAVE_HEADER_X = 60;
static const lv_coord_t UI_SLAVE_HEADER_Y = 4;
static const lv_coord_t UI_SLAVE_HEADER_W = 360;
static const lv_coord_t UI_SLAVE_HEADER_H = 54;
static const lv_coord_t UI_SLAVE_GRID_X = 8;
static const lv_coord_t UI_SLAVE_GRID_Y = 64;
static const lv_coord_t UI_SLAVE_GRID_W = 464;
static const lv_coord_t UI_SLAVE_GRID_H = 248;
static const lv_coord_t UI_GRID_GAP = 6;
#define UI_DEBUG 1

#if UI_DEBUG
#define UI_LOG(fmt, ...) Serial.printf("[UI] " fmt, ##__VA_ARGS__)
#define DIMMER_LOG(fmt, ...) Serial.printf("[DIMMER] " fmt, ##__VA_ARGS__)
#else
#define UI_LOG(...)
#define DIMMER_LOG(...)
#endif

typedef struct {
  lv_obj_t *cont;
  lv_obj_t *title;
  lv_obj_t *current_label;
  lv_obj_t *status_led;
  lv_obj_t *status_label;
} local_device_ui_t;

typedef struct {
  lv_obj_t *cont;
  lv_obj_t *title;
  lv_obj_t *status_led;
  lv_obj_t *status_label;
} remote_device_ui_t;

typedef struct {
  lv_obj_t *page;
  lv_obj_t *header;
  lv_obj_t *header_title;
  lv_obj_t *header_subtitle;
  remote_device_ui_t devices[MASTER_MAX_DEVICES_PER_SLAVE];
} slave_page_ui_t;

typedef struct {
  uint8_t slaveSlot;
  uint8_t deviceIndex;
} remote_button_ref_t;

typedef struct {
  lv_obj_t *slider;
  lv_obj_t *label;
} dimmer_ui_t;

static lv_obj_t *page0 = nullptr;
static lv_obj_t *nav_btn_left = nullptr;
static lv_obj_t *nav_btn_right = nullptr;
static slave_page_ui_t g_slave_pages[MASTER_MAX_SLAVES];
static remote_button_ref_t g_remote_button_refs[MASTER_MAX_SLAVES][MASTER_MAX_DEVICES_PER_SLAVE];
static local_device_ui_t g_local_devices[3];
static dimmer_ui_t g_dimmers[1 + MASTER_MAX_SLAVES];

static uint8_t g_brightness_percent = 100;
static bool g_syncing_dimmers = false;
static uint8_t g_page = 0;
static bool g_fault_p0[3] = {false, false, false};

static void ui_show_page(uint8_t page);
static void nav_left_cb(lv_event_t *e);
static void nav_right_cb(lv_event_t *e);
static void bring_nav_to_front();
static void update_nav_buttons();
static void slider_event_cb(lv_event_t *e);
static void local_device_click_cb(lv_event_t *e);
static void remote_device_click_cb(lv_event_t *e);

static void style_card(lv_obj_t *cont, uint32_t bgColor);
static void set_grid_cell(lv_obj_t *obj, uint8_t col, uint8_t row);
static void configure_card_title(lv_obj_t *label);
static void sync_dimmer_ui();
static void set_dimmer_slot(uint8_t slot, lv_obj_t *slider, lv_obj_t *label);
static void clear_slave_dimmer_slots();
static lv_obj_t *create_dimmer_card(lv_obj_t *parent, uint8_t dimmerSlot);
static void create_slave_header(lv_obj_t *parent, uint8_t slaveSlot, const SlaveInfo *slave);
static void create_page0(lv_obj_t *parent);
static void create_slave_page(lv_obj_t *parent, uint8_t slaveSlot);
static void render_remote_device(remote_device_ui_t *ui, const SlaveInfo *slave, const DeviceInfo *device);

static uint8_t total_pages()
{
  return 1 + master_model_get_slave_count();
}

void ui_create_screen()
{
  lv_obj_t *scr = lv_scr_act();
  UI_LOG("create screen\n");

  lv_obj_set_style_bg_color(scr, lv_color_hex(0x101820), 0);
  lv_obj_set_style_bg_grad_color(scr, lv_color_hex(0x203050), 0);
  lv_obj_set_style_bg_grad_dir(scr, LV_GRAD_DIR_VER, 0);
  lv_obj_set_style_pad_all(scr, 0, 0);

  page0 = lv_obj_create(scr);
  lv_obj_set_size(page0, UI_SCREEN_W, UI_SCREEN_H);
  lv_obj_set_style_pad_all(page0, UI_PAGE_PAD, 0);
  lv_obj_clear_flag(page0, LV_OBJ_FLAG_SCROLLABLE);
  create_page0(page0);

  ui_refresh_slave_pages();

  nav_btn_left = lv_btn_create(scr);
  lv_obj_set_size(nav_btn_left, UI_NAV_W, UI_NAV_H);
  lv_obj_align(nav_btn_left, LV_ALIGN_TOP_LEFT, UI_NAV_MARGIN, UI_NAV_MARGIN);
  lv_obj_add_event_cb(nav_btn_left, nav_left_cb, LV_EVENT_CLICKED, NULL);
  lv_obj_t *lblL = lv_label_create(nav_btn_left);
  lv_label_set_text(lblL, LV_SYMBOL_LEFT);
  lv_obj_center(lblL);

  nav_btn_right = lv_btn_create(scr);
  lv_obj_set_size(nav_btn_right, UI_NAV_W, UI_NAV_H);
  lv_obj_align(nav_btn_right, LV_ALIGN_TOP_RIGHT, -UI_NAV_MARGIN, UI_NAV_MARGIN);
  lv_obj_add_event_cb(nav_btn_right, nav_right_cb, LV_EVENT_CLICKED, NULL);
  lv_obj_t *lblR = lv_label_create(nav_btn_right);
  lv_label_set_text(lblR, LV_SYMBOL_RIGHT);
  lv_obj_center(lblR);

  ui_show_page(0);
}

static void style_card(lv_obj_t *cont, uint32_t bgColor)
{
  lv_obj_set_style_radius(cont, UI_CARD_RADIUS, 0);
  lv_obj_set_style_bg_opa(cont, LV_OPA_80, 0);
  lv_obj_set_style_bg_color(cont, lv_color_hex(bgColor), 0);
  lv_obj_set_style_border_width(cont, 1, 0);
  lv_obj_set_style_border_color(cont, lv_color_hex(0x3A4A60), 0);
  lv_obj_set_style_pad_all(cont, UI_CARD_PAD, 0);
  lv_obj_clear_flag(cont, LV_OBJ_FLAG_SCROLLABLE);
}

static void set_grid_cell(lv_obj_t *obj, uint8_t col, uint8_t row)
{
  lv_obj_set_grid_cell(obj,
                       LV_GRID_ALIGN_STRETCH, col, 1,
                       LV_GRID_ALIGN_STRETCH, row, 1);
}

static void configure_card_title(lv_obj_t *label)
{
  lv_obj_set_width(label, LV_PCT(100));
  lv_label_set_long_mode(label, LV_LABEL_LONG_DOT);
  lv_obj_set_style_text_align(label, LV_TEXT_ALIGN_CENTER, 0);
  lv_obj_set_style_text_color(label, lv_color_hex(0xFFFFFF), 0);
  lv_obj_set_style_text_font(label, &lv_font_montserrat_14, 0);
}

static void set_dimmer_slot(uint8_t slot, lv_obj_t *slider, lv_obj_t *label)
{
  if (slot >= 1 + MASTER_MAX_SLAVES) return;

  g_dimmers[slot].slider = slider;
  g_dimmers[slot].label = label;
}

static void clear_slave_dimmer_slots()
{
  for (uint8_t i = 1; i < 1 + MASTER_MAX_SLAVES; i++) {
    g_dimmers[i].slider = nullptr;
    g_dimmers[i].label = nullptr;
  }
}

static void set_dimmer_label(lv_obj_t *label)
{
  if (!label) return;

  char buf[8];
  lv_snprintf(buf, sizeof(buf), "%u", g_brightness_percent);
  lv_label_set_text(label, buf);
}

static void sync_dimmer_ui()
{
  g_syncing_dimmers = true;
  for (uint8_t i = 0; i < 1 + MASTER_MAX_SLAVES; i++) {
    if (!g_dimmers[i].slider) continue;
    lv_slider_set_value(g_dimmers[i].slider, g_brightness_percent, LV_ANIM_OFF);
    set_dimmer_label(g_dimmers[i].label);
  }
  g_syncing_dimmers = false;
}

static lv_obj_t *create_dimmer_card(lv_obj_t *parent, uint8_t dimmerSlot)
{
  lv_obj_t *cont = lv_obj_create(parent);
  style_card(cont, 0x1C2838);

  lv_obj_t *ctrl_title = lv_label_create(cont);
  lv_label_set_text(ctrl_title, "Dimmer");
  lv_obj_set_style_text_color(ctrl_title, lv_color_hex(0xFFFFFF), 0);
  lv_obj_set_style_text_font(ctrl_title, &lv_font_montserrat_14, 0);
  lv_obj_align(ctrl_title, LV_ALIGN_TOP_LEFT, 0, 0);

  lv_obj_t *sun_led = lv_obj_create(cont);
  lv_obj_set_size(sun_led, 18, 18);
  lv_obj_align(sun_led, LV_ALIGN_TOP_RIGHT, 0, 0);
  lv_obj_set_style_radius(sun_led, LV_RADIUS_CIRCLE, 0);
  lv_obj_set_style_bg_color(sun_led, lv_color_hex(0xFFD700), 0);
  lv_obj_set_style_bg_opa(sun_led, LV_OPA_COVER, 0);
  lv_obj_clear_flag(sun_led, LV_OBJ_FLAG_SCROLLABLE);

  lv_obj_t *slider = lv_slider_create(cont);
  lv_obj_set_width(slider, LV_PCT(86));
  lv_slider_set_range(slider, 10, 100);
  lv_slider_set_value(slider, g_brightness_percent, LV_ANIM_OFF);
  lv_obj_align(slider, LV_ALIGN_CENTER, 0, 0);

  lv_obj_t *label = lv_label_create(cont);
  set_dimmer_label(label);
  lv_obj_set_style_text_color(label, lv_color_hex(0xFFFFFF), 0);
  lv_obj_align_to(label, slider, LV_ALIGN_OUT_BOTTOM_MID, 0, 8);

  set_dimmer_slot(dimmerSlot, slider, label);
  lv_obj_add_event_cb(slider, slider_event_cb, LV_EVENT_VALUE_CHANGED, label);
  DIMMER_LOG("create slot=%u value=%u page=%u\n", dimmerSlot, g_brightness_percent, g_page);
  return cont;
}

static void create_page0(lv_obj_t *scr)
{
  static lv_coord_t col_dsc[] = {LV_GRID_FR(1), LV_GRID_FR(1), LV_GRID_TEMPLATE_LAST};
  static lv_coord_t row_dsc[] = {LV_GRID_FR(1), LV_GRID_FR(1), LV_GRID_TEMPLATE_LAST};

  lv_obj_set_layout(scr, LV_LAYOUT_GRID);
  lv_obj_set_grid_dsc_array(scr, col_dsc, row_dsc);

  for (uint8_t i = 0; i < 3; i++) {
    uint8_t row = i / 2;
    uint8_t col = i % 2;

    lv_obj_t *cont = lv_obj_create(scr);
    g_local_devices[i].cont = cont;

    set_grid_cell(cont, col, row);
    style_card(cont, 0x182232);

    lv_obj_add_flag(cont, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(cont, local_device_click_cb, LV_EVENT_CLICKED, NULL);

    lv_obj_t *title = lv_label_create(cont);
    g_local_devices[i].title = title;
    char tbuf[16];
    snprintf(tbuf, sizeof(tbuf), "Device %u", i + 1);
    lv_label_set_text(title, tbuf);
    lv_obj_set_style_text_color(title, lv_color_hex(0xFFFFFF), 0);
    lv_obj_set_style_text_font(title, &lv_font_montserrat_14, 0);
    lv_obj_align(title, LV_ALIGN_TOP_LEFT, 0, 0);

    lv_obj_t *current_label = lv_label_create(cont);
    g_local_devices[i].current_label = current_label;
    lv_label_set_text(current_label, "I = 0.00 A");
    lv_obj_set_style_text_color(current_label, lv_color_hex(0xD0E0FF), 0);
    lv_obj_set_style_text_font(current_label, &lv_font_montserrat_14, 0);
    lv_obj_align(current_label, LV_ALIGN_LEFT_MID, 0, -10);

    lv_obj_t *led = lv_led_create(cont);
    g_local_devices[i].status_led = led;
    lv_obj_set_size(led, 18, 18);
    lv_obj_align(led, LV_ALIGN_BOTTOM_LEFT, 0, -2);
    lv_led_off(led);

    lv_obj_t *status_label = lv_label_create(cont);
    g_local_devices[i].status_label = status_label;
    lv_label_set_text(status_label, "OFF");
    lv_obj_set_style_text_color(status_label, lv_color_hex(0xFF7070), 0);
    lv_obj_set_style_text_font(status_label, &lv_font_montserrat_14, 0);
    lv_obj_align_to(status_label, led, LV_ALIGN_OUT_RIGHT_MID, 6, 0);

    ui_set_device_state(i, 0.0f, false);
  }

  lv_obj_t *cont_ctrl = create_dimmer_card(scr, 0);
  set_grid_cell(cont_ctrl, 1, 1);
}

static void create_slave_header(lv_obj_t *parent, uint8_t slaveSlot, const SlaveInfo *slave)
{
  if (!parent || !slave) return;

  lv_obj_t *header = lv_obj_create(parent);
  g_slave_pages[slaveSlot].header = header;
  lv_obj_set_size(header, UI_SLAVE_HEADER_W, UI_SLAVE_HEADER_H);
  lv_obj_set_pos(header, UI_SLAVE_HEADER_X, UI_SLAVE_HEADER_Y);
  style_card(header, 0x1C2838);
  lv_obj_set_style_pad_all(header, UI_CARD_PAD, 0);

  lv_obj_t *title = lv_label_create(header);
  g_slave_pages[slaveSlot].header_title = title;
  lv_obj_set_width(title, UI_SLAVE_HEADER_W - (UI_CARD_PAD * 2));
  lv_label_set_long_mode(title, LV_LABEL_LONG_DOT);
  lv_label_set_text(title, slave->name);
  lv_obj_set_style_text_color(title, lv_color_hex(0xFFFFFF), 0);
  lv_obj_set_style_text_font(title, &lv_font_montserrat_14, 0);
  lv_obj_set_style_text_align(title, LV_TEXT_ALIGN_CENTER, 0);
  lv_obj_center(title);
  g_slave_pages[slaveSlot].header_subtitle = nullptr;

  UI_LOG("render header slave_id=%u name=\"%s\" len=%u\n",
         slave->id,
         slave->name,
         (unsigned)strlen(slave->name));
}

void ui_refresh_slave_pages()
{
  lv_obj_t *scr = lv_scr_act();
  clear_slave_dimmer_slots();
  UI_LOG("refresh start slave_count=%u current_page=%u total_pages=%u brightness=%u\n",
         master_model_get_slave_count(),
         g_page,
         total_pages(),
         g_brightness_percent);

  for (uint8_t i = 0; i < MASTER_MAX_SLAVES; i++) {
    if (g_slave_pages[i].page) {
      lv_obj_del(g_slave_pages[i].page);
      memset(&g_slave_pages[i], 0, sizeof(g_slave_pages[i]));
    }
  }

  uint8_t slaveCount = master_model_get_slave_count();
  if (slaveCount > MASTER_MAX_SLAVES) slaveCount = MASTER_MAX_SLAVES;

  for (uint8_t i = 0; i < slaveCount; i++) {
    lv_obj_t *page = lv_obj_create(scr);
    g_slave_pages[i].page = page;
    lv_obj_set_size(page, UI_SCREEN_W, UI_SCREEN_H);
    lv_obj_set_style_pad_all(page, UI_PAGE_PAD, 0);
    lv_obj_clear_flag(page, LV_OBJ_FLAG_SCROLLABLE);
    SlaveInfo *slave = master_model_get_slave_by_index(i);
    UI_LOG("create slave page slot=%u slave_id=%u page_obj=%p\n",
           i,
           slave ? slave->id : 255,
           page);
    create_slave_page(page, i);
  }

  if (g_page >= total_pages()) g_page = total_pages() - 1;
  sync_dimmer_ui();
  ui_show_page(g_page);
  UI_LOG("refresh done current_page=%u total_pages=%u\n", g_page, total_pages());
}

void ui_update_slave_name(uint8_t slaveId)
{
  int8_t slot = master_model_get_slave_index(slaveId);
  if (slot < 0 || slot >= MASTER_MAX_SLAVES) return;

  SlaveInfo *slave = master_model_get_slave_by_index((uint8_t)slot);
  lv_obj_t *title = g_slave_pages[slot].header_title;
  if (!slave || !title) return;

  lv_label_set_text(title, slave->name);
  UI_LOG("update slave name slave=%u name=\"%s\"\n", slaveId, slave->name);
}

void ui_update_device_name(uint8_t slaveId, uint8_t deviceIndex)
{
  int8_t slot = master_model_get_slave_index(slaveId);
  if (slot < 0 || slot >= MASTER_MAX_SLAVES || deviceIndex >= MASTER_MAX_DEVICES_PER_SLAVE) return;

  SlaveInfo *slave = master_model_get_slave_by_index((uint8_t)slot);
  lv_obj_t *title = g_slave_pages[slot].devices[deviceIndex].title;
  if (!slave || !title) return;

  lv_label_set_text(title, slave->devices[deviceIndex].name);
  UI_LOG("update device name slave=%u device=%u name=\"%s\"\n",
         slaveId, deviceIndex + 1, slave->devices[deviceIndex].name);
}

static void create_slave_page(lv_obj_t *scr, uint8_t slaveSlot)
{
  SlaveInfo *slave = master_model_get_slave_by_index(slaveSlot);
  if (!slave) return;

  create_slave_header(scr, slaveSlot, slave);

  lv_obj_t *grid = lv_obj_create(scr);
  lv_obj_set_size(grid, UI_SLAVE_GRID_W, UI_SLAVE_GRID_H);
  lv_obj_set_pos(grid, UI_SLAVE_GRID_X, UI_SLAVE_GRID_Y);
  lv_obj_set_style_bg_opa(grid, LV_OPA_TRANSP, 0);
  lv_obj_set_style_border_width(grid, 0, 0);
  lv_obj_set_style_pad_all(grid, 0, 0);
  lv_obj_set_style_pad_row(grid, UI_GRID_GAP, 0);
  lv_obj_set_style_pad_column(grid, UI_GRID_GAP, 0);
  lv_obj_clear_flag(grid, LV_OBJ_FLAG_SCROLLABLE);

  static lv_coord_t col_dsc[] = {LV_GRID_FR(1), LV_GRID_FR(1), LV_GRID_TEMPLATE_LAST};
  static lv_coord_t row_dsc[] = {LV_GRID_FR(1), LV_GRID_FR(1), LV_GRID_FR(1), LV_GRID_TEMPLATE_LAST};
  lv_obj_set_layout(grid, LV_LAYOUT_GRID);
  lv_obj_set_grid_dsc_array(grid, col_dsc, row_dsc);

  for (uint8_t i = 0; i < slave->deviceCount && i < MASTER_MAX_DEVICES_PER_SLAVE; i++) {
    uint8_t row = i / 2;
    uint8_t col = i % 2;

    lv_obj_t *cont = lv_obj_create(grid);
    g_slave_pages[slaveSlot].devices[i].cont = cont;

    set_grid_cell(cont, col, row);
    style_card(cont, 0x182232);

    g_remote_button_refs[slaveSlot][i].slaveSlot = slaveSlot;
    g_remote_button_refs[slaveSlot][i].deviceIndex = i;
    lv_obj_add_flag(cont, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(cont,
                        remote_device_click_cb,
                        LV_EVENT_CLICKED,
                        &g_remote_button_refs[slaveSlot][i]);

    lv_obj_t *devTitle = lv_label_create(cont);
    g_slave_pages[slaveSlot].devices[i].title = devTitle;
    lv_label_set_text(devTitle, slave->devices[i].name);
    configure_card_title(devTitle);
    lv_obj_align(devTitle, LV_ALIGN_TOP_MID, 0, 0);
    UI_LOG("render device title slave=%u device=%u name=\"%s\" len=%u\n",
           slave->id,
           i + 1,
           slave->devices[i].name,
           (unsigned)strlen(slave->devices[i].name));

    lv_obj_t *led = lv_led_create(cont);
    g_slave_pages[slaveSlot].devices[i].status_led = led;
    lv_obj_set_size(led, 18, 18);
    lv_obj_align(led, LV_ALIGN_BOTTOM_LEFT, 0, -2);

    lv_obj_t *label = lv_label_create(cont);
    g_slave_pages[slaveSlot].devices[i].status_label = label;
    lv_obj_set_style_text_font(label, &lv_font_montserrat_14, 0);
    lv_obj_align_to(label, led, LV_ALIGN_OUT_RIGHT_MID, 6, 0);

    render_remote_device(&g_slave_pages[slaveSlot].devices[i], slave, &slave->devices[i]);
  }

  uint8_t dimmerIndex = slave->deviceCount;
  if (dimmerIndex > MASTER_MAX_DEVICES_PER_SLAVE) dimmerIndex = MASTER_MAX_DEVICES_PER_SLAVE;
  lv_obj_t *dimmer = create_dimmer_card(grid, slaveSlot + 1);
  set_grid_cell(dimmer, dimmerIndex % 2, dimmerIndex / 2);
}

static void render_remote_device(remote_device_ui_t *ui, const SlaveInfo *slave, const DeviceInfo *device)
{
  if (!ui || !slave || !device || !ui->cont) return;

  lv_color_t bg = lv_color_hex(0x182232);
  const char *text = "Unknown";
  lv_color_t textColor = lv_color_hex(0xFFD166);
  bool ledOn = false;

  if (!slave->online && slave->protocol != SlaveProtocol::LegacyText) {
    text = "Offline";
    textColor = lv_color_hex(0xFFD166);
  } else if (device->fault == FaultState::OverCurrent) {
    bg = lv_color_hex(0xFF6B6B);
    text = "OverLoad";
    textColor = lv_color_hex(0xFFFFFF);
  } else if (device->fault == FaultState::ProtocolError) {
    text = "Protocol";
    textColor = lv_color_hex(0xFFD166);
  } else if (device->pending.active || device->state == DeviceState::Pending) {
    text = "Pending";
    textColor = lv_color_hex(0xFFFFFF);
  } else if (device->state == DeviceState::On) {
    text = "ON";
    textColor = lv_color_hex(0x70FF70);
    ledOn = true;
  } else if (device->state == DeviceState::Off) {
    text = "OFF";
    textColor = lv_color_hex(0xFF7070);
  }

  lv_obj_set_style_bg_color(ui->cont, bg, 0);
  if (ledOn) {
    lv_led_on(ui->status_led);
  } else {
    lv_led_off(ui->status_led);
  }
  lv_label_set_text(ui->status_label, text);
  lv_obj_set_style_text_color(ui->status_label, textColor, 0);
}

void ui_set_device_state(uint8_t idx, float current, bool on)
{
  if (idx >= 3) return;

  local_device_ui_t *d = &g_local_devices[idx];
  if (!d->cont) return;

  char buf[24];
  snprintf(buf, sizeof(buf), "I = %.2f A", current);
  lv_label_set_text(d->current_label, buf);

  if (g_fault_p0[idx]) return;

  if (on) {
    lv_led_on(d->status_led);
    lv_label_set_text(d->status_label, "ON");
    lv_obj_set_style_text_color(d->status_label, lv_color_hex(0x70FF70), 0);
  } else {
    lv_led_off(d->status_led);
    lv_label_set_text(d->status_label, "OFF");
    lv_obj_set_style_text_color(d->status_label, lv_color_hex(0xFF7070), 0);
  }
}

void ui_set_device_fault(uint8_t idx, bool fault)
{
  if (idx >= 3) return;
  g_fault_p0[idx] = fault;

  if (!g_local_devices[idx].cont) return;

  lv_obj_set_style_bg_color(
      g_local_devices[idx].cont,
      fault ? lv_color_hex(0xE74C3C) : lv_color_hex(0x182232),
      0);

  if (fault) {
    lv_led_off(g_local_devices[idx].status_led);
    lv_label_set_text(g_local_devices[idx].status_label, "OverLoad");
    lv_obj_set_style_text_color(g_local_devices[idx].status_label, lv_color_hex(0xFFFFFF), 0);
  } else {
    lv_label_set_text(g_local_devices[idx].status_label, "OFF");
    lv_obj_set_style_text_color(g_local_devices[idx].status_label, lv_color_hex(0xFF7070), 0);
  }
}

static void slider_event_cb(lv_event_t *e)
{
  if (g_syncing_dimmers) return;

  lv_obj_t *s = lv_event_get_target(e);
  int16_t v = lv_slider_get_value(s);
  if (v < 10) v = 10;
  if (v > 100) v = 100;

  g_brightness_percent = (uint8_t)v;
  backlight_set_brightness(g_brightness_percent);
  sync_dimmer_ui();
  DIMMER_LOG("changed value=%u current_page=%u\n", g_brightness_percent, g_page);
}

static void ui_show_page(uint8_t page)
{
  g_page = page;
  UI_LOG("show page=%u total_pages=%u\n", g_page, total_pages());

  if (page0) lv_obj_add_flag(page0, LV_OBJ_FLAG_HIDDEN);

  for (uint8_t i = 0; i < MASTER_MAX_SLAVES; i++) {
    if (g_slave_pages[i].page) lv_obj_add_flag(g_slave_pages[i].page, LV_OBJ_FLAG_HIDDEN);
  }

  if (g_page == 0 && page0) {
    lv_obj_clear_flag(page0, LV_OBJ_FLAG_HIDDEN);
    update_nav_buttons();
    return;
  }

  uint8_t slaveSlot = g_page - 1;
  if (slaveSlot < MASTER_MAX_SLAVES && g_slave_pages[slaveSlot].page) {
    lv_obj_clear_flag(g_slave_pages[slaveSlot].page, LV_OBJ_FLAG_HIDDEN);
  }

  update_nav_buttons();
}

static void update_nav_buttons()
{
  uint8_t pages = total_pages();
  UI_LOG("nav update page=%u total_pages=%u\n", g_page, pages);

  if (nav_btn_left) {
    if (g_page > 0) {
      lv_obj_clear_flag(nav_btn_left, LV_OBJ_FLAG_HIDDEN);
    } else {
      lv_obj_add_flag(nav_btn_left, LV_OBJ_FLAG_HIDDEN);
    }
  }

  if (nav_btn_right) {
    if (g_page + 1 < pages) {
      lv_obj_clear_flag(nav_btn_right, LV_OBJ_FLAG_HIDDEN);
    } else {
      lv_obj_add_flag(nav_btn_right, LV_OBJ_FLAG_HIDDEN);
    }
  }

  bring_nav_to_front();
}

static void bring_nav_to_front()
{
  if (nav_btn_left) lv_obj_move_foreground(nav_btn_left);
  if (nav_btn_right) lv_obj_move_foreground(nav_btn_right);
}

static void nav_left_cb(lv_event_t *e)
{
  (void)e;
  if (g_page == 0) return;
  ui_show_page(g_page - 1);
}

static void nav_right_cb(lv_event_t *e)
{
  (void)e;
  uint8_t pages = total_pages();
  if (pages == 0 || g_page + 1 >= pages) return;
  ui_show_page(g_page + 1);
}

static void local_device_click_cb(lv_event_t *e)
{
  lv_obj_t *target = lv_event_get_current_target(e);

  for (uint8_t i = 0; i < 3; i++) {
    if (g_local_devices[i].cont == target) {
      ui_on_device_clicked(i);
      break;
    }
  }
}

static void remote_device_click_cb(lv_event_t *e)
{
  remote_button_ref_t *ref = (remote_button_ref_t *)lv_event_get_user_data(e);
  if (!ref) return;

  SlaveInfo *slave = master_model_get_slave_by_index(ref->slaveSlot);
  if (!slave || ref->deviceIndex >= slave->deviceCount) return;

  DeviceInfo *device = &slave->devices[ref->deviceIndex];
  if (device->fault == FaultState::OverCurrent || device->pending.active) return;
  if (!slave->online && slave->protocol != SlaveProtocol::LegacyText) return;
  if (device->state != DeviceState::On && device->state != DeviceState::Off) return;

  bool requestedOn = (device->state == DeviceState::Off);
  uint8_t sequence = can_send_device_command(slave->id, ref->deviceIndex, requestedOn);
  if (master_model_start_pending(slave->id, ref->deviceIndex, requestedOn, sequence)) {
    render_remote_device(&g_slave_pages[ref->slaveSlot].devices[ref->deviceIndex], slave, device);
  }
}

uint8_t ui_get_page()
{
  return g_page;
}
