// ============================================================================  
// src/disp/oled.cpp — SSD1306 128x32, аппаратный I2C, реализация DispEngine.  
// Порт af_oled.cpp (RP2040_audio_dsp): bit-bang -> TwoWire, big-режим удалён,  
// статус-строка — состояние маяка вместо DSP.  
// ============================================================================  
  
#include "oled.h"
#include "../beacon_state.h"
#include "../board_init.h"
#include "../vfo/vfo_iface.h"
#include "../vfo/vfo.h"
#include "../vfo/vfo_pdds.h"
#include "../modes/rtty.h"
#include "../trx/tx_seq.h"
#include "../ui/enc_ui.h"
#include "../keyer.h"
#include <Wire.h>
  
// ---------------------------------------------------------------------------  
// Шрифт 5x7, ASCII 0x20..0x7F (классический SSD1306 font, column-major)  
// ---------------------------------------------------------------------------  
static const uint8_t FONT5x7[][5] = {  
    {0x00,0x00,0x00,0x00,0x00}, // ' '  
    {0x00,0x00,0x5F,0x00,0x00}, // '!'  
    {0x00,0x07,0x00,0x07,0x00}, // '"'  
    {0x14,0x7F,0x14,0x7F,0x14}, // '#'  
    {0x24,0x2A,0x7F,0x2A,0x12}, // '$'  
    {0x23,0x13,0x08,0x64,0x62}, // '%'  
    {0x36,0x49,0x55,0x22,0x50}, // '&'  
    {0x00,0x05,0x03,0x00,0x00}, // '''  
    {0x00,0x1C,0x22,0x41,0x00}, // '('  
    {0x00,0x41,0x22,0x1C,0x00}, // ')'  
    {0x14,0x08,0x3E,0x08,0x14}, // '*'  
    {0x08,0x08,0x3E,0x08,0x08}, // '+'  
    {0x00,0x50,0x30,0x00,0x00}, // ','  
    {0x08,0x08,0x08,0x08,0x08}, // '-'  
    {0x00,0x60,0x60,0x00,0x00}, // '.'  
    {0x20,0x10,0x08,0x04,0x02}, // '/'  
    {0x3E,0x51,0x49,0x45,0x3E}, // '0'  
    {0x00,0x42,0x7F,0x40,0x00}, // '1'  
    {0x42,0x61,0x51,0x49,0x46}, // '2'  
    {0x21,0x41,0x45,0x4B,0x31}, // '3'  
    {0x18,0x14,0x12,0x7F,0x10}, // '4'  
    {0x27,0x45,0x45,0x45,0x39}, // '5'  
    {0x3C,0x4A,0x49,0x49,0x30}, // '6'  
    {0x01,0x71,0x09,0x05,0x03}, // '7'  
    {0x36,0x49,0x49,0x49,0x36}, // '8'  
    {0x06,0x49,0x49,0x29,0x1E}, // '9'  
    {0x00,0x36,0x36,0x00,0x00}, // ':'  
    {0x00,0x56,0x36,0x00,0x00}, // ';'  
    {0x08,0x14,0x22,0x41,0x00}, // '<'  
    {0x14,0x14,0x14,0x14,0x14}, // '='  
    {0x00,0x41,0x22,0x14,0x08}, // '>'  
    {0x02,0x01,0x51,0x09,0x06}, // '?'  
    {0x32,0x49,0x79,0x41,0x3E}, // '@'  
    {0x7E,0x11,0x11,0x11,0x7E}, // 'A'  
    {0x7F,0x49,0x49,0x49,0x36}, // 'B'  
    {0x3E,0x41,0x41,0x41,0x22}, // 'C'  
    {0x7F,0x41,0x41,0x22,0x1C}, // 'D'  
    {0x7F,0x49,0x49,0x49,0x41}, // 'E'  
    {0x7F,0x09,0x09,0x09,0x01}, // 'F'  
    {0x3E,0x41,0x49,0x49,0x7A}, // 'G'  
    {0x7F,0x08,0x08,0x08,0x7F}, // 'H'  
    {0x00,0x41,0x7F,0x41,0x00}, // 'I'  
    {0x20,0x40,0x41,0x3F,0x01}, // 'J'  
    {0x7F,0x08,0x14,0x22,0x41}, // 'K'  
    {0x7F,0x40,0x40,0x40,0x40}, // 'L'  
    {0x7F,0x02,0x0C,0x02,0x7F}, // 'M'  
    {0x7F,0x04,0x08,0x10,0x7F}, // 'N'  
    {0x3E,0x41,0x41,0x41,0x3E}, // 'O'  
    {0x7F,0x09,0x09,0x09,0x06}, // 'P'  
    {0x3E,0x41,0x51,0x21,0x5E}, // 'Q'  
    {0x7F,0x09,0x19,0x29,0x46}, // 'R'  
    {0x46,0x49,0x49,0x49,0x31}, // 'S'  
    {0x01,0x01,0x7F,0x01,0x01}, // 'T'  
    {0x3F,0x40,0x40,0x40,0x3F}, // 'U'  
    {0x1F,0x20,0x40,0x20,0x1F}, // 'V'  
    {0x3F,0x40,0x38,0x40,0x3F}, // 'W'  
    {0x63,0x14,0x08,0x14,0x63}, // 'X'  
    {0x07,0x08,0x70,0x08,0x07}, // 'Y'  
    {0x61,0x51,0x49,0x45,0x43}, // 'Z'  
    {0x00,0x7F,0x41,0x41,0x00}, // '['  
    {0x02,0x04,0x08,0x10,0x20}, // '\'  
    {0x00,0x41,0x41,0x7F,0x00}, // ']'  
    {0x04,0x02,0x01,0x02,0x04}, // '^'  
    {0x40,0x40,0x40,0x40,0x40}, // '_'  
    {0x00,0x01,0x02,0x04,0x00}, // '`'  
    {0x20,0x54,0x54,0x54,0x78}, // 'a'  
    {0x7F,0x48,0x44,0x44,0x38}, // 'b'  
    {0x38,0x44,0x44,0x44,0x20}, // 'c'  
    {0x38,0x44,0x44,0x48,0x7F}, // 'd'  
    {0x38,0x54,0x54,0x54,0x18}, // 'e'  
    {0x08,0x7E,0x09,0x01,0x02}, // 'f'  
    {0x0C,0x52,0x52,0x52,0x3E}, // 'g'  
    {0x7F,0x08,0x04,0x04,0x78}, // 'h'  
    {0x00,0x44,0x7D,0x40,0x00}, // 'i'  
    {0x20,0x40,0x44,0x3D,0x00}, // 'j'  
    {0x7F,0x10,0x28,0x44,0x00}, // 'k'  
    {0x00,0x41,0x7F,0x40,0x00}, // 'l'  
    {0x7C,0x04,0x18,0x04,0x78}, // 'm'  
    {0x7C,0x08,0x04,0x04,0x78}, // 'n'  
    {0x38,0x44,0x44,0x44,0x38}, // 'o'  
    {0x7C,0x14,0x14,0x14,0x08}, // 'p'  
    {0x08,0x14,0x14,0x18,0x7C}, // 'q'  
    {0x7C,0x08,0x04,0x04,0x08}, // 'r'  
    {0x48,0x54,0x54,0x54,0x20}, // 's'  
    {0x04,0x3F,0x44,0x40,0x20}, // 't'  
    {0x3C,0x40,0x40,0x20,0x7C}, // 'u'  
    {0x1C,0x20,0x40,0x20,0x1C}, // 'v'  
    {0x3C,0x40,0x30,0x40,0x3C}, // 'w'  
    {0x44,0x28,0x10,0x28,0x44}, // 'x'  
    {0x0C,0x50,0x50,0x50,0x3C}, // 'y'  
    {0x44,0x64,0x54,0x4C,0x44}, // 'z'  
    {0x00,0x08,0x36,0x41,0x00}, // '{'  
    {0x00,0x00,0x7F,0x00,0x00}, // '|'  
    {0x00,0x41,0x36,0x08,0x00}, // '}'  
    {0x10,0x08,0x08,0x10,0x08}, // '~'  
};  

// ---------------------------------------------------------------------------  
// Кириллица 5x7: А..Я (0..31), а..я (32..63), Ё=64, ё=65  
// ---------------------------------------------------------------------------  
static const uint8_t FONT5x7_RU[][5] = {  
    {0x7C,0x12,0x11,0x12,0x7C}, // А  
    {0x7F,0x49,0x49,0x49,0x33}, // Б  
    {0x7F,0x49,0x49,0x49,0x36}, // В  
    {0x7F,0x01,0x01,0x01,0x01}, // Г
    {0x60,0x1E,0x11,0x1F,0x60}, // Д  
    {0x7F,0x49,0x49,0x49,0x41}, // Е  
    {0x77,0x08,0x7F,0x08,0x77}, // Ж  
    {0x22,0x41,0x49,0x49,0x36}, // З  
    {0x7F,0x10,0x08,0x04,0x7F}, // И    
    {0x7F,0x11,0x0A,0x04,0x7F}, // Й — И + галочка (бит0 в col1, бит1 в col2)  
    {0x7F,0x08,0x14,0x22,0x41}, // К  
    {0x20,0x40,0x3F,0x01,0x7F}, // Л  
    {0x7F,0x02,0x0C,0x02,0x7F}, // М  
    {0x7F,0x08,0x08,0x08,0x7F}, // Н  
    {0x3E,0x41,0x41,0x41,0x3E}, // О  
    {0x7F,0x01,0x01,0x01,0x7F}, // П    
    {0x7F,0x09,0x09,0x09,0x06}, // Р  
    {0x3E,0x41,0x41,0x41,0x22}, // С  
    {0x01,0x01,0x7F,0x01,0x01}, // Т  
    {0x47,0x28,0x10,0x08,0x07}, // У  
    {0x1C,0x22,0x7F,0x22,0x1C}, // Ф  
    {0x63,0x14,0x08,0x14,0x63}, // Х  
    {0x7F,0x40,0x40,0x40,0xFF}, // Ц  
    {0x07,0x08,0x08,0x08,0x7F}, // Ч  
    {0x7F,0x40,0x7F,0x40,0x7F}, // Ш  
    {0x7F,0x40,0x7F,0x40,0xFF}, // Щ  
    {0x01,0x7F,0x48,0x48,0x30}, // Ъ  
    {0x7F,0x48,0x48,0x30,0x7F}, // Ы  
    {0x7F,0x48,0x48,0x48,0x30}, // Ь  
    {0x00,0x41,0x49,0x49,0x3F}, // Э
    {0x7F,0x08,0x3E,0x41,0x3E}, // Ю  
    {0x46,0x29,0x19,0x09,0x7F}, // Я  
    {0x20,0x54,0x54,0x54,0x78}, // а  
    {0x38,0x44,0x44,0x44,0x28}, // б  
    {0x38,0x54,0x54,0x54,0x18}, // в  
    {0x7C,0x04,0x04,0x04,0x04}, // г  
    {0x60,0x3C,0x24,0x24,0x3C}, // д  
    {0x38,0x54,0x54,0x54,0x18}, // е  
    {0x6C,0x10,0x7C,0x10,0x6C}, // ж  
    {0x44,0x44,0x54,0x54,0x28}, // з  
    {0x7C,0x20,0x10,0x08,0x7C}, // и  
    {0x7C,0x21,0x10,0x09,0x7C}, // й  
    {0x7C,0x10,0x28,0x44,0x00}, // к  
    {0x20,0x40,0x3C,0x04,0x7C}, // л  
    {0x7C,0x08,0x10,0x08,0x7C}, // м  
    {0x7C,0x10,0x10,0x10,0x7C}, // н  
    {0x38,0x44,0x44,0x44,0x38}, // о  
    {0x7C,0x04,0x04,0x04,0x7C}, // п    
    {0xFC,0x24,0x24,0x24,0x18}, // р  
    {0x38,0x44,0x44,0x44,0x28}, // с  
    {0x04,0x04,0x7C,0x04,0x04}, // т  
    {0x9C,0x50,0x50,0x50,0x3C}, // у  
    {0x30,0x48,0xFE,0x49,0x30}, // ф  
    {0x44,0x28,0x10,0x28,0x44}, // х  
    {0x7C,0x40,0x40,0x40,0xFC}, // ц  
    {0x0C,0x10,0x10,0x10,0x7C}, // ч  
    {0x7C,0x40,0x7C,0x40,0x7C}, // ш  
    {0x7C,0x40,0x7C,0x40,0xFC}, // щ  
    {0x04,0x7C,0x50,0x50,0x20}, // ъ  
    {0x7C,0x50,0x50,0x20,0x7C}, // ы  
    {0x7C,0x50,0x50,0x50,0x20}, // ь  
    {0x28,0x44,0x54,0x54,0x38}, // э  
    {0x7C,0x10,0x38,0x44,0x38}, // ю  
    {0x48,0x54,0x34,0x14,0x7C}, // я  
    {0x7F,0x4B,0x49,0x4B,0x41}, // Ё — Е + две точки сверху  
    {0x38,0x56,0x54,0x56,0x18}, // ё — е + две точки сверху  
};  

// Таблица глифов 16x24 для цифр '0'..'9' (из af_oled.cpp репозитория RP2040_audio_dsp:
// скопируйте первые 10 элементов FONT16x24 из src/modes/af_oled.cpp сюда)
extern const uint8_t kBigDigits16x24[10][16][3];

static char   s_big8_prev[10];
static int8_t s_ul_prev = -2;
static bool   s_big_active = false;
  
// ---------------------------------------------------------------------------  
// Состояние  
// ---------------------------------------------------------------------------  

// ===========================================================================
// НАСТРОЙКИ АВТОМАТИЧЕСКОЙ ЯРКОСТИ OLED (в одном месте)
// ===========================================================================
static const uint8_t  OLED_DIM_CONTRAST   = 8u;      // дежурная яркость (сильное затухание, 0..255)
static const uint8_t  OLED_FULL_CONTRAST  = 255u;     // полная яркость при активности (100%)
static const uint32_t OLED_DIM_TIMEOUT_MS = 10000UL;  // время до снижения яркости, мс
// ===========================================================================

static bool     oled_ok;  
static uint8_t  oled_dirty_pages;   // битовая маска грязных страниц 0..3 (0x0F = все 4)
static TwoWire* s_wire;  
static uint8_t  s_wire_no;
static uint8_t  s_sda;
static uint8_t  s_scl;
static uint8_t  s_addr;  

static uint8_t  s_cur_contrast  = 0xFF;
static uint32_t s_last_act_ms   = 0;

bool oled_get_pins(uint8_t* sda, uint8_t* scl) {
  if (!oled_ok || s_sda == 0xFF || s_scl == 0xFF) return false;
  if (sda) *sda = s_sda;
  if (scl) *scl = s_scl;
  return true;
}

void oled_notify_activity(void) {
  s_last_act_ms = millis();
}


static char     oled_lines[OLED_ROWS][OLED_COLS + 1];  
static uint8_t  oled_col;  
static uint8_t  oled_utf8_hi;  
static char     oled_status_prev[OLED_COLS];  
static char     oled_status1_prev[OLED_COLS];  
  
// Override служебной строки (msg_status): текст + дедлайн возврата к статусу  
static char     oled_ovr[OLED_COLS + 1];  
static uint32_t oled_ovr_until;  
static uint64_t oled_slot_until_us;  

void disp_tx_begin(void) {
  if (!oled_ok) return;
  for (uint8_t r = 2; r < OLED_ROWS; r++) {
    memset(oled_lines[r], ' ', OLED_COLS);
    oled_lines[r][OLED_COLS] = '\0';
  }
  oled_col = 0;
  oled_utf8_hi = 0;
  oled_slot_until_us = 0;
  oled_dirty_pages |= 0x0Cu;
}

void disp_tx_slot_us(uint32_t dur_us) {
  if (dur_us >= 12000UL) {
    oled_slot_until_us = time_us_64() + (uint64_t)(dur_us - 6000UL);
  }
}

static bool s_oled_owns_bus = false;

// Возврат пинов и частоты шины перед отрисовкой кадра (если Wire/Wire1 делится с RTC/Si5351)
static void oled_bus_restart(void) {
  if (!s_wire) return;
  s_wire->end();
  s_wire->setSDA(s_sda);
  s_wire->setSCL(s_scl);
  s_wire->begin();
  s_wire->setClock(400000);
  s_wire->setTimeout(50);
  s_oled_owns_bus = true;
}
  
// ---------------------------------------------------------------------------  
// SSD1306 primitives (аппаратный I2C, чанки <= 16 байт под TX-буфер TwoWire)  
// ---------------------------------------------------------------------------  
static bool oled_cmd(uint8_t c) {  
  s_wire->beginTransmission(s_addr);  
  s_wire->write(0x00);                    // Co=0, D/C=0 — команда  
  s_wire->write(c);  
  return s_wire->endTransmission() == 0;  
}  
  
static void oled_data(const uint8_t* d, uint16_t n) {  
  while (n > 0) {
    uint16_t chunk = (n > 16u) ? 16u : n;
    s_wire->beginTransmission(s_addr);  
    s_wire->write(0x40);                  // Co=0, D/C=1 — данные  
    for (uint16_t i = 0; i < chunk; i++) s_wire->write(*d++);  
    s_wire->endTransmission();  
    n -= chunk;
  }
}  
  
// ---------------------------------------------------------------------------  
// Рендер одной страницы текстового буфера -> GDDRAM (page 0..3, ~3.5 мс на I2C)  
// ---------------------------------------------------------------------------  
static void oled_render_page(uint8_t page) {  
  oled_cmd(0x20); oled_cmd(0x02);
  oled_cmd(0xB0 + page);
  oled_cmd(0x00);  
  oled_cmd(0x10);  
  uint8_t buf[OLED_W];  
  for (uint8_t col = 0; col < OLED_COLS; col++) {  
    uint8_t c = (uint8_t)oled_lines[page][col];  
    const uint8_t* g;  
    if (c >= 0x80 && c < 0x80 + 66)  g = FONT5x7_RU[c - 0x80];  
    else if (c >= 0x20 && c <= 0x7E) g = FONT5x7[c - 0x20];  
    else                             g = FONT5x7[0];  
    for (uint8_t k = 0; k < 5; k++) buf[col * 6 + k] = g[k];  
    buf[col * 6 + 5] = 0x00;  
  }  
  buf[126] = 0; buf[127] = 0;  
  oled_data(buf, OLED_W);  
}  

// Вспомогательный рендер одной страницы (1..3) крупных цифр 16x24:
// 8 разрядов (100МГц..10Гц) с шагом 15 px и двумя полупробелами по 4 px (8*15 + 2*4 = 128 px)
static void oled_render_big_page(uint8_t page, const char* big8, int8_t ul_col) {
  static const uint8_t kDigitX[8] = { 0, 15, 30, 49, 64, 79, 98, 113 };
  oled_cmd(0x20); oled_cmd(0x02);
  oled_cmd(0xB0 + page);
  oled_cmd(0x00);
  oled_cmd(0x10);
  uint8_t buf[OLED_W];
  memset(buf, 0x00, sizeof(buf));
  for (uint8_t i = 0; i < 8; i++) {
    uint8_t x0 = kDigitX[i];
    char c = big8[i];
    if (c >= '0' && c <= '9') {
      uint8_t d = (uint8_t)(c - '0');
      for (uint8_t col = 0; col < 15; col++) {
        buf[x0 + col] = kBigDigits16x24[d][col][page - 1];
      }
    }
    if (page == 3 && (int8_t)i == ul_col) {
      for (uint8_t col = 1; col < 13; col++) {
        buf[x0 + col] |= 0x80u;
      }
    }
  }
  oled_data(buf, OLED_W);
}

  
// ---------------------------------------------------------------------------  
// UTF-8 -> кодировка буфера (кириллица = 0x80+index), запись в строку row  
// ---------------------------------------------------------------------------  
static void oled_write_row(uint8_t row, const char* s) {  
  memset(oled_lines[row], ' ', OLED_COLS);  
  oled_lines[row][OLED_COLS] = '\0';  
  uint8_t col = 0, hi = 0;  
  for (const char* p = s; *p && col < OLED_COLS; p++) {  
    uint8_t b = (uint8_t)*p;  
    char c = (char)b;  
    if (hi) {  
      uint8_t h = hi; hi = 0;  
      if (h == 0xD0 && b >= 0x90 && b <= 0xBF)      c = (char)(0x80 + (b - 0x90));  
      else if (h == 0xD1 && b >= 0x80 && b <= 0x8F) c = (char)(0x80 + 16 + (b - 0x80));  
      else if (h == 0xD0 && b == 0x81)              c = (char)(0x80 + 64);  
      else if (h == 0xD1 && b == 0x91)              c = (char)(0x80 + 65);  
      else continue;  
    } else if (b == 0xD0 || b == 0xD1) { hi = b; continue; }  
    oled_lines[row][col++] = c;  
  }  
}  
  
// ---------------------------------------------------------------------------  
// Строка 0: override (msg_status) или постоянный статус автомата  
// ---------------------------------------------------------------------------  
static void oled_build_status(void) {  
  char line0[32];  
  char line1[32];
  line1[0] = 0;

  bool active_tx = (rt.is_transmitting || rt.state == ST_TX_PREPARE || rt.state == ST_TX_ACTIVE);

  if (oled_ovr[0] && (int32_t)(millis() - oled_ovr_until) < 0) {  
    strncpy(line0, oled_ovr, sizeof(line0) - 1);  
    line0[sizeof(line0) - 1] = 0;  
  } else if (keyer_cw_tx_mode() || (rt.tx_owner == TX_OWNER_KEY && active_tx)) {
    oled_ovr[0] = 0;
    keyer_status_lines(line0, sizeof(line0), line1, sizeof(line1));
  } else if (tx_seq_freq_hz() > 0) {
    oled_ovr[0] = 0;
    tx_seq_status_lines(active_tx, line0, sizeof(line0), line1, sizeof(line1));
  } else {  

    oled_ovr[0] = 0;  
    static const char* st_names[] = {  
      "INIT","TEST","IDLE","MEAS","LOG","CFG","PREP","TX","STOP","SLP","ERR"  
    };  
    const char* st = (rt.state < ST_COUNT) ? st_names[rt.state] : "?";  
    const char* be = (rt.active_backend == VFO_BACKEND_DDS)    ? "DDS"  
                   : (rt.active_backend == VFO_BACKEND_SI5351) ? "SI"  
                   : "--";  
    snprintf(line0, sizeof(line0), "OFF %s %s", st, be);  
    snprintf(line1, sizeof(line1), "Standby");
  }  

  oled_write_row(0, line0);  
  if (memcmp(oled_lines[0], oled_status_prev, OLED_COLS) != 0) {  
    memcpy(oled_status_prev, oled_lines[0], OLED_COLS);  
    oled_dirty_pages |= 0x01u;  
  }  

  oled_write_row(1, line1);
  if (memcmp(oled_lines[1], oled_status1_prev, OLED_COLS) != 0) {
    memcpy(oled_status1_prev, oled_lines[1], OLED_COLS);
    oled_dirty_pages |= 0x02u;
  }
}  
  
// ---------------------------------------------------------------------------  
// Реализация DispEngine  
// ---------------------------------------------------------------------------  
static bool eng_init(uint8_t wire_no, uint8_t sda, uint8_t scl, uint8_t addr) {  
  s_wire_no = wire_no;
  s_sda     = sda;
  s_scl     = scl;
  s_wire    = wire_no ? &Wire1 : &Wire;  
  s_addr    = addr;  
  s_wire->end();  
  s_wire->setSDA(sda);  
  s_wire->setSCL(scl);  
  s_wire->begin();  
  s_wire->setClock(400000);               // SSD1306 держит 400 кГц  
  s_wire->setTimeout(50);  
  delay(50);                              // SSD1306 power-up  
  
  // Проверка присутствия: ACK на адрес  
  s_wire->beginTransmission(s_addr);  
  oled_ok = (s_wire->endTransmission() == 0);  
  if (!oled_ok) return false;  
  
  static const uint8_t init_seq[] = {  
    0xAE,       // display off  
    0xD5, 0x80, // clock div  
    0xA8, 0x1F, // multiplex = 31 (32 строки)  
    0xD3, 0x00, // display offset  
    0x40,       // start line 0  
    0x8D, 0x14, // charge pump on  
    0x20, 0x02, // page addressing mode
    0xA1,       // segment remap (flip)  
    0xC8,       // COM scan dec  
    0xDA, 0x02,              // COM pins config (128x32)  
    0x81, OLED_DIM_CONTRAST, // дежурная яркость при старте  
    0xD9, 0xF1,              // precharge  
    0xDB, 0x40, // VCOMH  
    0xA4,       // display from RAM  
    0xA6,       // normal  
    0xAF,       // display on  
  };  
  for (uint8_t i = 0; i < sizeof(init_seq); i++) oled_cmd(init_seq[i]);  
  
  memset(oled_status_prev, 0xFF, sizeof(oled_status_prev)); // первый рендер  
  memset(oled_status1_prev, 0xFF, sizeof(oled_status1_prev));
  oled_ovr[0] = 0;  
  oled_ovr_until = 0;  
  for (uint8_t r = 0; r < OLED_ROWS; r++) {  
    memset(oled_lines[r], ' ', OLED_COLS);  
    oled_lines[r][OLED_COLS] = '\0';  
  }  
  oled_col = 0;  
  oled_dirty_pages = 0x0Fu;  
  s_cur_contrast  = OLED_DIM_CONTRAST;
  s_last_act_ms   = 0;
  s_oled_owns_bus = true;
  return true;  
}  
  
static void eng_poll(void) {
  if (!oled_ok) return;

  uint8_t target_contrast = (s_last_act_ms != 0 && (uint32_t)(millis() - s_last_act_ms) < OLED_DIM_TIMEOUT_MS)
                            ? OLED_FULL_CONTRAST
                            : OLED_DIM_CONTRAST;
  bool shared_bus = (device_DS[0] == 1 && device_DS[1] == s_wire_no && (device_DS[2] != s_sda || device_DS[3] != s_scl)) ||
                    (device_SI[0] == 1 && device_SI[1] == s_wire_no && (device_SI[2] != s_sda || device_SI[3] != s_scl));

  if (target_contrast != s_cur_contrast) {
    bool si_tx = (rt.is_transmitting && rt.active_backend == VFO_BACKEND_SI5351);
    if (true) {
      if (shared_bus) oled_bus_restart();
      oled_cmd(0x81);
      oled_cmd(target_contrast);
      s_cur_contrast = target_contrast;
      if (si_tx && device_SI[0] == 1 && device_SI[1] == s_wire_no) {
        s_wire->end();
        s_wire->setSDA(device_SI[2]);
        s_wire->setSCL(device_SI[3]);
        s_wire->begin();
        s_wire->setClock(400000);
        s_oled_owns_bus = false;
      }
    }
  }


  static bool s_was_enc_ui = false;
  static char prev_menu[4][OLED_COLS];

  if (enc_ui_owns_oled()) {
    s_was_enc_ui = true;

    if (enc_ui_is_big_freq()) {
      char l0[32];
      char b8[10];
      int8_t ul = -1;
      enc_ui_render_big_freq(l0, sizeof(l0), b8, &ul);
      oled_write_row(0, l0);
      if (memcmp(oled_lines[0], oled_status_prev, OLED_COLS) != 0) {
        memcpy(oled_status_prev, oled_lines[0], OLED_COLS);
        oled_dirty_pages |= 0x01u;
      }
      if (!s_big_active || strncmp(b8, s_big8_prev, 8) != 0 || ul != s_ul_prev) {
        s_big_active = true;
        memcpy(s_big8_prev, b8, 8);
        s_ul_prev = ul;
        oled_dirty_pages |= 0x0Eu;
      }
    } else {
      s_big_active = false;
      char mlines[4][22];
      enc_ui_render_menu(mlines);
      for (uint8_t r = 0; r < OLED_ROWS; r++) {
        oled_write_row(r, mlines[r]);
        if (memcmp(oled_lines[r], prev_menu[r], OLED_COLS) != 0) {
          memcpy(prev_menu[r], oled_lines[r], OLED_COLS);
          oled_dirty_pages |= (uint8_t)(1u << r);
        }
      }
      // Синхронизируем кэш статуса, чтобы при выходе из меню экран обновился полностью
      memset(oled_status_prev, 0xFF, sizeof(oled_status_prev));
      memset(oled_status1_prev, 0xFF, sizeof(oled_status1_prev));
    }
  } else {
    if (s_big_active || s_was_enc_ui) {
      s_big_active = false;
      s_was_enc_ui = false;
      memset(prev_menu,         0xFF, sizeof(prev_menu));
      memset(oled_status_prev,  0xFF, sizeof(oled_status_prev));
      memset(oled_status1_prev, 0xFF, sizeof(oled_status1_prev));
      for (uint8_t r = 2; r < OLED_ROWS; r++) {
        memset(oled_lines[r], ' ', OLED_COLS);
        oled_lines[r][OLED_COLS] = '\0';
      }
      oled_col = 0;
      oled_dirty_pages |= 0x0Fu;
    }
    oled_build_status();
  }

  if (!oled_dirty_pages) return;

  bool fast_enc = enc_ui_owns_oled();
  bool si_tx    = (rt.is_transmitting && rt.active_backend == VFO_BACKEND_SI5351);
  // Разрешаем мгновенную перерисовку при любом недавнем действии валкодера (в т.ч. при возврате на экран 1/5)
  bool enc_just_used = fast_enc || (s_last_act_ms != 0 && (uint32_t)(millis() - s_last_act_ms) < 500UL);

  if (si_tx) {
    if (!enc_just_used) return;
  } else if (rt.state == ST_TX_ACTIVE) {
    bool cw_win   = (pdds_cw_mode && !vfo_is_keyed());
    bool rtty_win = rtty_display_window_ok();
    bool slot_win = (oled_slot_until_us != 0 && time_us_64() < oled_slot_until_us);
    if (!cw_win && !rtty_win && !slot_win && !enc_just_used) return;
    oled_slot_until_us = 0;
  }

  if (shared_bus) {
    oled_bus_restart();
  }

  for (uint8_t page = 0; page < OLED_ROWS; page++) {
    if (oled_dirty_pages & (1u << page)) {
      oled_dirty_pages &= ~(1u << page);
      if (s_big_active && page >= 1) {
        oled_render_big_page(page, s_big8_prev, s_ul_prev);
      } else {
        oled_render_page(page);
      }
      if (!enc_just_used) break;
    }
  }

  // Если шина Wire1 общая с Si5351 и идёт передача — сразу возвращаем пины синтезатору
  if (si_tx && device_SI[0] == 1 && device_SI[1] == s_wire_no) {
    s_wire->end();
    s_wire->setSDA(device_SI[2]);
    s_wire->setSCL(device_SI[3]);
    s_wire->begin();
    s_wire->setClock(400000);
    s_oled_owns_bus = false;
  }
}
  
static void eng_putc(char c) {  
  if (!oled_ok) return;  
  uint8_t b = (uint8_t)c;  
  if (oled_utf8_hi) {  
    uint8_t hi = oled_utf8_hi; oled_utf8_hi = 0;  
    if (hi == 0xD0 && b >= 0x90 && b <= 0xBF)      c = (char)(0x80 + (b - 0x90));  
    else if (hi == 0xD1 && b >= 0x80 && b <= 0x8F) c = (char)(0x80 + 16 + (b - 0x80));  
    else if (hi == 0xD0 && b == 0x81)              c = (char)(0x80 + 64);  
    else if (hi == 0xD1 && b == 0x91)              c = (char)(0x80 + 65);  
    else return;  
  } else if (b == 0xD0 || b == 0xD1) {  
    oled_utf8_hi = b; return;  
  }  
  if (c == '\n' || oled_col >= OLED_COLS) {  
    memcpy(oled_lines[2], oled_lines[3], OLED_COLS + 1);  
    memset(oled_lines[3], ' ', OLED_COLS);  
    oled_lines[3][OLED_COLS] = '\0';  
    oled_col = 0;  
    oled_dirty_pages |= 0x0Cu;            // скролл только строк 2..3 (строки 0..1 — статус)
    if (c == '\n') return;  
  }  
  oled_lines[3][oled_col++] = c;  
  oled_dirty_pages |= (1u << 3);          // изменилась только строка 3
}  
  
static void eng_text(uint8_t row, const char* s) {  
  if (!oled_ok || row >= OLED_ROWS) return;  
  oled_write_row(row, s);  
  oled_dirty_pages |= (1u << row);  
}  
  
static void eng_status(const char* s) {  
  if (!oled_ok) return;  
  strncpy(oled_ovr, s, OLED_COLS);  
  oled_ovr[OLED_COLS] = 0;  
  oled_ovr_until = millis() + 3000;       // 3 с поверх статуса  
}  
  
static void eng_clear(void) {  
  if (!oled_ok) return;  
  for (uint8_t r = 0; r < OLED_ROWS; r++) {  
    memset(oled_lines[r], ' ', OLED_COLS);  
    oled_lines[r][OLED_COLS] = '\0';  
  }  
  oled_col = 0;  
  oled_dirty_pages = 0x0Fu;  
}  
  
static bool eng_present(void) { return oled_ok; }  
  
static const DispEngine s_oled_engine = {  
  eng_init, eng_poll, eng_putc, eng_text, eng_status, eng_clear, eng_present,  
  OLED_ROWS, OLED_COLS  
};  
  
const DispEngine* disp_engine_oled(void) { return &s_oled_engine; }

