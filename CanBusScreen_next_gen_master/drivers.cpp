#include <Arduino.h>
#include "drivers.h"

#include <SPI.h>
#include <Arduino_GFX_Library.h>
#include <XPT2046_Touchscreen.h>



// ---------- TFT pins ----------
#define TFT_SCK   12
#define TFT_MOSI  13
#define TFT_MISO  11
#define TFT_CS    10
#define TFT_DC    14
#define TFT_RST   18
#define TFT_BL    8


// ---------- TOUCH pins ----------
#define TOUCH_CLK   36
#define TOUCH_CS    37
#define TOUCH_MOSI  38
#define TOUCH_MISO  47
#define TOUCH_IRQ   48

// ---------- צבעים ----------
#define BLACK   0x0000

// ---------- Arduino_GFX ----------
static Arduino_ESP32SPI *bus = new Arduino_ESP32SPI(
TFT_DC, TFT_CS, TFT_SCK, TFT_MOSI, TFT_MISO
);

// מסך ILI9488 ב-18bit
static Arduino_ILI9488_18bit *gfx = new Arduino_ILI9488_18bit(
bus,
TFT_RST,
3,      // rotation
false
);

// ---------- TOUCH ----------
static SPIClass touchSPI(FSPI);
static XPT2046_Touchscreen ts(TOUCH_CS, TOUCH_IRQ);

// כיול משוער – תכוון לפי מה שמדפיס RAW
#define TS_X_MIN 300
#define TS_X_MAX 3800
#define TS_Y_MIN 300
#define TS_Y_MAX 3800

// ---------- LVGL ----------
static lv_disp_draw_buf_t draw_buf;
static lv_color_t buf1[480 * 40];

// קדימה הצהרות פנימיות
static void my_disp_flush(lv_disp_drv_t *disp, const lv_area_t *area, lv_color_t *color_p);
static void my_touch_read(lv_indev_drv_t *indev, lv_indev_data_t *data);

// --------------------------------------------------
// אתחול חומרה
// --------------------------------------------------
static void init_serial() {
Serial.begin(115200);
delay(300);
}

// דימר תאורה אחורית בעזרת analogWrite (על בסיס LEDC של ESP32)
static void init_backlight() {
pinMode(TFT_BL, OUTPUT);
analogWrite(TFT_BL, 255);   // 100% בהירות בהתחלה (0..255)
}

void backlight_set_brightness(uint8_t percent) {
if (percent > 100) percent = 100;

uint32_t duty = (percent * 255) / 100;   // 0..100% -> 0..255
analogWrite(TFT_BL, duty);
}

static void init_display() {
if (!gfx->begin()) {
  Serial.println("gfx->begin() FAILED");
  while (1) delay(100);
}
gfx->fillScreen(BLACK);
}

static void init_touch() {
touchSPI.begin(TOUCH_CLK, TOUCH_MISO, TOUCH_MOSI, TOUCH_CS);
ts.begin(touchSPI);
ts.setRotation(1);
}

// --------------------------------------------------
// אתחול LVGL: תצוגה + קלט
// --------------------------------------------------
static void init_lvgl_display() {
lv_init();

lv_disp_draw_buf_init(&draw_buf, buf1, NULL, 480 * 40);

static lv_disp_drv_t disp_drv;
lv_disp_drv_init(&disp_drv);
disp_drv.hor_res = 480;
disp_drv.ver_res = 320;
disp_drv.flush_cb = my_disp_flush;
disp_drv.draw_buf = &draw_buf;
lv_disp_drv_register(&disp_drv);
}

static void init_lvgl_input() {
static lv_indev_drv_t indev_drv;
lv_indev_drv_init(&indev_drv);
indev_drv.type = LV_INDEV_TYPE_POINTER;
indev_drv.read_cb = my_touch_read;
lv_indev_drv_register(&indev_drv);
}

// --------------------------------------------------
// Driver למסך (LVGL -> GFX)
// --------------------------------------------------
static void my_disp_flush(lv_disp_drv_t *disp, const lv_area_t *area, lv_color_t *color_p)
{
int32_t w = (area->x2 - area->x1 + 1);
int32_t h = (area->y2 - area->y1 + 1);

gfx->draw16bitRGBBitmap(
  area->x1,
  area->y1,
  (uint16_t *)&color_p->full,
  w,
  h
);

lv_disp_flush_ready(disp);
}

// --------------------------------------------------
// Driver טאץ' (LVGL -> XPT2046)
// --------------------------------------------------
static void my_touch_read(lv_indev_drv_t *indev, lv_indev_data_t *data)
{
if (!ts.touched()) {
  data->state = LV_INDEV_STATE_REL;
  return;
}

TS_Point p = ts.getPoint();



// מיפוי למסך 480x320
int16_t x = map(p.x, TS_X_MIN, TS_X_MAX, 0, 480);
int16_t y = map(p.y, TS_Y_MIN, TS_Y_MAX, 0, 320);

// קלמפ
if (x < 0)   x = 0;
if (x > 479) x = 479;
if (y < 0)   y = 0;
if (y > 319) y = 319;

data->point.x = x;
data->point.y = y;
data->state   = LV_INDEV_STATE_PR;
}

// --------------------------------------------------
// פונקציות ציבוריות (header)
// --------------------------------------------------
void drivers_init() {
init_serial();
init_backlight();
init_display();
init_touch();
init_lvgl_display();
init_lvgl_input();

Serial.println("Drivers + LVGL initialized");
}

// טיפול ב-tick + רינדור של LVGL
void lvgl_task_handler() {
static uint32_t last_tick = millis();

uint32_t now = millis();
uint32_t diff = now - last_tick;
if (diff > 0) {
  lv_tick_inc(diff);
  last_tick = now;
}

lv_timer_handler();
}