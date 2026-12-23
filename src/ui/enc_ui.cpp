// ============================================================================
// src/ui/enc_ui.cpp — драйвер квадратурного энкодера, жестов кнопки и меню CW
// ============================================================================

#include "enc_ui.h"
#include "../keyer.h"
#include "../beacon_state.h"
#include "../storage/config_parser.h"
#include "../storage/file_manager.h"
#include "../storage/flash_store.h"

extern BeaconRuntime rt;
extern HwConfig      hw_cfg;

// ----------------------------------------------------------------------------
// Квадратурный декодер энкодера (ISR по CHANGE на A и B)
// ----------------------------------------------------------------------------
static int8_t            s_pin_a   = -1;
static int8_t            s_pin_b   = -1;
static int8_t            s_pin_btn = -1;
static volatile uint8_t  s_ab_prev = 0;
static volatile int8_t   s_ab_acc  = 0;
static volatile int32_t  s_enc_steps = 0;

// Таблица переходов Грея (4 тика на 1 щелчок; если энкодер 2-тиковый — делим на 2)
static const int8_t kQuadTab[16] = {
   0, -1, +1,  0,
  +1,  0,  0, -1,
  -1,  0,  0, +1,
   0, +1, -1,  0
};

static void enc_isr(void) {
  if (s_pin_a < 0 || s_pin_b < 0) return;
  uint8_t cur = ((uint8_t)(digitalRead(s_pin_a) == LOW) << 1) |
                 (uint8_t)(digitalRead(s_pin_b) == LOW);
  uint8_t idx = (s_ab_prev << 2) | cur;
  s_ab_prev = cur;
  s_ab_acc += kQuadTab[idx];
  if (s_ab_acc >= 4) {
    s_enc_steps++;
    s_ab_acc = 0;
  } else if (s_ab_acc <= -4) {
    s_enc_steps--;
    s_ab_acc = 0;
  }
}

// ----------------------------------------------------------------------------
// Состояние UI, жестов кнопки и отложенного сохранения во Flash (10 с)
// ----------------------------------------------------------------------------
enum UiScreen : uint8_t {
  UI_NORMAL = 0,      // главный экран (в режиме CW-TX = крупные цифры частоты 16x24)
  UI_MENU_LIST,       // список пунктов меню CW
  UI_MENU_EDIT        // редактирование значения выбранного пункта
};

static UiScreen s_screen       = UI_NORMAL;
static bool     s_locked       = false;   // блокировка вращения (удержание >= 3 с)
static bool     s_cursor_mode  = false;   // true = полоска-курсор активна (двигаем разряд)
static uint8_t  s_digit_idx    = 4;       // индекс в 8-значном числе (0=10МГц .. 4=1кГц .. 7=1Гц)
static uint8_t  s_menu_idx     = 0;       // текущий пункт меню CW (0..4)

// Жесты кнопки (антидребезг 25 мс, одиночный/двойной клик, удержание 0.6с / 3.0с)
static bool     s_btn_raw      = false;
static bool     s_btn_lvl      = false;
static uint32_t s_btn_deb_ms   = 0;
static uint32_t s_btn_down_ms  = 0;
static bool     s_hold_3s_done = false;
static bool     s_hold_06_done = false;
static uint8_t  s_click_cnt    = 0;
static uint32_t s_click_wait_ms = 0;

// Автосохранение в SET.TXT через 10 секунд бездействия
static bool     s_dirty_set    = false;
static uint32_t s_save_due_ms  = 0;

static void touch_autosave(void) {
  s_dirty_set   = true;
  s_save_due_ms = millis() + 10000UL;
}

// Замена или добавление числового тега [TAG]=val в буфере SET.TXT
static void set_txt_update_u32(const char* tag, uint32_t val) {
  const uint8_t* src = fm_file_data(FM_SET);
  uint32_t len = fm_file_size(FM_SET);
  static char buf[4080];
  char pat[24];
  int plen = snprintf(pat, sizeof(pat), "[%s]", tag);

  uint32_t out = 0;
  bool replaced = false;
  uint32_t i = 0;
  while (i < len && out + 64 < sizeof(buf)) {
    uint32_t line_start = i;
    while (i < len && src[i] != '\n') i++;
    uint32_t line_end = i;
    if (i < len && src[i] == '\n') i++;

    if (!replaced && (int)(line_end - line_start) >= plen &&
        memcmp(src + line_start, pat, (size_t)plen) == 0) {
      out += (uint32_t)snprintf(buf + out, sizeof(buf) - out, "[%s]=%lu\r\n",
                                tag, (unsigned long)val);
      replaced = true;
    } else {
      uint32_t copy_n = line_end - line_start;
      if (out + copy_n + 2 < sizeof(buf)) {
        memcpy(buf + out, src + line_start, copy_n);
        out += copy_n;
        // Нормализуем перевод строки
        while (out > 0 && (buf[out - 1] == '\r' || buf[out - 1] == '\n')) out--;
        buf[out++] = '\r';
        buf[out++] = '\n';
      }
    }
  }
  if (!replaced && out + 48 < sizeof(buf)) {
    out += (uint32_t)snprintf(buf + out, sizeof(buf) - out, "[%s]=%lu\r\n",
                              tag, (unsigned long)val);
  }
  fm_file_write(FM_SET, (const uint8_t*)buf, out);
}

static void flush_autosave_to_flash(void) {
  if (!s_dirty_set) return;
  if (rt.is_transmitting || keyer_tx() || millis() < 5000UL) {
    s_save_due_ms = millis() + 2000UL;
    return;
  }
  s_dirty_set = false;
  set_txt_update_u32("KEY_FREQ",    keyer_get_freq_hz());
  set_txt_update_u32("KEY_WPM",     keyer_wpm());
  set_txt_update_u32("KEY_TONE_HZ", keyer_tone_hz());
  set_txt_update_u32("KEY_MODE",    keyer_mode());
  set_txt_update_u32("KEY_WEIGHT",  hw_cfg.key_weight);
  flash_store_request(FREQ_CONFIG);
  rt.config_pending = true;
  Serial.println(F("[ENC] автосохранение параметров CW в SET.TXT"));
}

// ----------------------------------------------------------------------------
// Поразрядная математика частоты (8 знаков: 10 МГц .. 1 Гц)
// ----------------------------------------------------------------------------
static const uint32_t kPow10[8] = {
  10000000UL, 1000000UL, 100000UL, 10000UL, 1000UL, 100UL, 10UL, 1UL
};

static void step_freq_digit(int32_t steps) {
  if (steps == 0 || s_digit_idx >= 8) return;
  uint32_t f = keyer_get_freq_hz();
  uint32_t step = kPow10[s_digit_idx];

  // Обнуляем все разряды правее выбранного, затем прибавляем steps * step
  // со сквозным переносом/заёмом в старшие разряды.
  uint32_t base = (f / step) * step;
  int64_t nf = (int64_t)base + (int64_t)steps * (int64_t)step;
  if (nf < 8000LL)      nf = 8000LL;
  if (nf > 256000000LL) nf = 256000000LL;
  keyer_set_freq_hz((uint32_t)nf);
  touch_autosave();
}

static void zero_lower_digits(void) {
  if (s_digit_idx >= 7) return;
  uint32_t f = keyer_get_freq_hz();
  uint32_t step = kPow10[s_digit_idx];
  uint32_t nf = (f / step) * step;
  if (nf < 8000UL) nf = 8000UL;
  keyer_set_freq_hz(nf);
  touch_autosave();
}

// ----------------------------------------------------------------------------
// QRP-диапазоны CW для быстрого прыжка из меню
// ----------------------------------------------------------------------------
struct QrpBand { const char* name; uint32_t freq_hz; };
static const QrpBand kQrpBands[] = {
  { "160m (1.836)",  1836000UL },
  { "80m  (3.555)",  3555000UL },
  { "40m  (7.030)",  7030000UL },
  { "30m  (10.116)", 10116000UL },
  { "20m  (14.060)", 14060000UL },
  { "17m  (18.086)", 18086000UL },
  { "15m  (21.060)", 21060000UL },
  { "12m  (24.906)", 24906000UL },
  { "10m  (28.060)", 28060000UL },
};
static uint8_t s_band_idx = 4; // 20m

enum CwMenuItem : uint8_t {
  M_CW_WPM = 0,
  M_CW_TONE,
  M_CW_MODE,
  M_CW_WEIGHT,
  M_CW_BAND,
  M_CW_COUNT
};

static const char* key_mode_label(uint8_t m) {
  switch (m) {
    case 1: return "Iambic A";
    case 2: return "Iambic B";
    case 3: return "Straight";
    case 4: return "Bug";
    case 5: return "Ultimatic";
    case 6: return "Plain";
    default: return "OFF";
  }
}

static void handle_rotate(int32_t steps) {
  if (steps == 0 || s_locked) return;

  if (s_screen == UI_NORMAL) {
    if (!keyer_cw_tx_mode()) return;
    if (s_cursor_mode) {
      int pos = (int)s_digit_idx + (int)steps;
      while (pos < 0) pos += 8;
      while (pos >= 8) pos -= 8;
      s_digit_idx = (uint8_t)pos;
    } else {
      step_freq_digit(steps);
    }
    return;
  }

  if (s_screen == UI_MENU_LIST) {
    int idx = (int)s_menu_idx + (int)steps;
    while (idx < 0) idx += M_CW_COUNT;
    while (idx >= M_CW_COUNT) idx -= M_CW_COUNT;
    s_menu_idx = (uint8_t)idx;
    return;
  }

  if (s_screen == UI_MENU_EDIT) {
    switch (s_menu_idx) {
      case M_CW_WPM: {
        int w = (int)keyer_wpm() + (int)steps;
        w = constrain(w, 5, 60);
        keyer_set_wpm((uint8_t)w); // приоритет «кто последний»: перекрывает АЦП до поворота ручки
        hw_cfg.key_wpm = (uint8_t)w;
        touch_autosave();
        break;
      }
      case M_CW_TONE: {
        int t = (int)keyer_tone_hz() + (int)steps * 10;
        t = constrain(t, 200, 2000);
        hw_cfg.key_tone_hz = (uint16_t)t;
        keyer_set_tone_hz((uint16_t)t);
        touch_autosave();
        break;
      }
      case M_CW_MODE: {
        int m = (int)keyer_mode() + (int)steps;
        while (m < 1) m += 6;
        while (m > 6) m -= 6;
        hw_cfg.key_mode = (uint8_t)m;
        keyer_set_mode((uint8_t)m);
        touch_autosave();
        break;
      }
      case M_CW_WEIGHT: {
        int wt = (int)hw_cfg.key_weight + (int)steps;
        wt = constrain(wt, 50, 150);
        hw_cfg.key_weight = (uint8_t)wt;
        touch_autosave();
        break;
      }
      case M_CW_BAND: {
        int nb = (int)s_band_idx + (int)steps;
        int cnt = (int)(sizeof(kQrpBands) / sizeof(kQrpBands[0]));
        while (nb < 0) nb += cnt;
        while (nb >= cnt) nb -= cnt;
        s_band_idx = (uint8_t)nb;
        keyer_set_freq_hz(kQrpBands[s_band_idx].freq_hz);
        touch_autosave();
        break;
      }
      default: break;
    }
  }
}

static void on_single_click(void) {
  if (s_screen == UI_NORMAL) {
    if (!keyer_cw_tx_mode()) return;
    s_cursor_mode = !s_cursor_mode; // 1-е нажатие: полоска вкл, 2-е: полоска выкл
  } else if (s_screen == UI_MENU_LIST) {
    s_screen = UI_MENU_EDIT;
  } else if (s_screen == UI_MENU_EDIT) {
    s_screen = UI_MENU_LIST;
  }
}

static void on_double_click(void) {
  if (s_screen == UI_NORMAL && keyer_cw_tx_mode() && s_cursor_mode) {
    zero_lower_digits(); // сброс в 0 младших разрядов правее подчёркнутого
  }
}

static void on_medium_hold(void) {
  if (s_screen == UI_NORMAL) {
    if (!keyer_cw_tx_mode()) return; // Этап 2 добавит меню Маяка здесь
    s_cursor_mode = false;
    s_screen = UI_MENU_LIST;
  } else {
    s_screen = UI_NORMAL;
  }
}

// ----------------------------------------------------------------------------
// Публичный API
// ----------------------------------------------------------------------------
void enc_ui_init(void) {
  if (s_pin_a >= 0) { detachInterrupt(digitalPinToInterrupt(s_pin_a)); s_pin_a = -1; }
  if (s_pin_b >= 0) { detachInterrupt(digitalPinToInterrupt(s_pin_b)); s_pin_b = -1; }
  s_pin_btn = -1;
  s_enc_steps = 0;
  s_ab_acc = 0;

  if (hw_cfg.pin_enc_a >= 0 && hw_cfg.pin_enc_b >= 0 &&
      hw_cfg.pin_enc_a != hw_cfg.pin_enc_b) {
    s_pin_a = hw_cfg.pin_enc_a;
    s_pin_b = hw_cfg.pin_enc_b;
    pinMode(s_pin_a, INPUT_PULLUP);
    pinMode(s_pin_b, INPUT_PULLUP);
    s_ab_prev = ((uint8_t)(digitalRead(s_pin_a) == LOW) << 1) |
                 (uint8_t)(digitalRead(s_pin_b) == LOW);
    attachInterrupt(digitalPinToInterrupt(s_pin_a), enc_isr, CHANGE);
    attachInterrupt(digitalPinToInterrupt(s_pin_b), enc_isr, CHANGE);
    Serial.printf("[ENC] A=%d B=%d BTN=%d\n",
                  (int)s_pin_a, (int)s_pin_b, (int)hw_cfg.pin_enc_btn);
  }
  if (hw_cfg.pin_enc_btn >= 0) {
    s_pin_btn = hw_cfg.pin_enc_btn;
    pinMode(s_pin_btn, INPUT_PULLUP);
  }
}

void enc_ui_poll(void) {
  uint32_t now = millis();

  // Если вышли из режима CW-TX тумблером — закрываем меню CW
  if (!keyer_cw_tx_mode() && s_screen != UI_NORMAL) {
    s_screen = UI_NORMAL;
    s_cursor_mode = false;
  }

  // 1. Забираем накопленные шаги энкодера из ISR
  int32_t steps = 0;
  noInterrupts();
  steps = s_enc_steps;
  s_enc_steps = 0;
  interrupts();
  if (steps != 0) handle_rotate(steps);

  // 2. Опрос кнопки энкодера (жесты: клик, двойной клик, удержание 0.6с, удержание 3.0с)
  if (s_pin_btn >= 0) {
    bool raw = (digitalRead(s_pin_btn) == LOW);
    if (raw != s_btn_raw) {
      s_btn_raw    = raw;
      s_btn_deb_ms = now;
    } else if (raw != s_btn_lvl && (uint32_t)(now - s_btn_deb_ms) >= 25) {
      s_btn_lvl = raw;
      if (s_btn_lvl) {
        // Кнопка нажата
        s_btn_down_ms  = now;
        s_hold_3s_done = false;
        s_hold_06_done = false;
      } else {
        // Кнопка отпущена
        if (!s_hold_3s_done && !s_hold_06_done) {
          s_click_cnt++;
          s_click_wait_ms = now + 280UL; // окно ожидания второго клика
        }
      }
    }

    if (s_btn_lvl) {
      uint32_t held = now - s_btn_down_ms;
      if (!s_hold_3s_done && held >= 3000UL) {
        s_hold_3s_done = true;
        s_click_cnt = 0;
        s_locked = !s_locked;
        Serial.printf("[ENC] вращение %s\n", s_locked ? "LOCKED" : "UNLOCKED");
      }
    } else if (s_click_cnt > 0 && (int32_t)(now - s_click_wait_ms) >= 0) {
      uint8_t c = s_click_cnt;
      s_click_cnt = 0;
      if (c >= 2) on_double_click();
      else        on_single_click();
    }

    // Проверка среднего удержания (0.6..2.9 с) при отпускании:
    static bool prev_lvl = false;
    if (prev_lvl && !s_btn_lvl && !s_hold_3s_done) {
      uint32_t held = now - s_btn_down_ms;
      if (held >= 600UL && held < 3000UL) {
        s_click_cnt = 0;
        on_medium_hold();
      }
    }
    prev_lvl = s_btn_lvl;
  }

  // 3. Проверка таймера автосохранения в SET.TXT (10 сек бездействия)
  if (s_dirty_set && (int32_t)(now - s_save_due_ms) >= 0) {
    flush_autosave_to_flash();
  }
}

bool enc_ui_owns_oled(void) {
  return keyer_cw_tx_mode() || (s_screen != UI_NORMAL);
}

bool enc_ui_is_menu_open(void) {
  return (s_screen != UI_NORMAL);
}

void enc_ui_render_cw_vfo(char* line0, size_t len0, char* big8, int8_t* underline_col) {
  uint32_t f = keyer_get_freq_hz();
  if (f > 99999999UL) f = 99999999UL;
  // Формат ровно 8 символов (слева пробел для частот < 10 МГц, напр. " 7030000")
  snprintf(big8, 9, "%8lu", (unsigned long)f);

  const char* st = keyer_tx() ? " TX" : "OFF";
  const char* lk = s_locked ? "[L]" : "KEY";
  snprintf(line0, len0, "%s %s %2uWPM %4uHz",
           st, lk, (unsigned)keyer_wpm(), (unsigned)keyer_tone_hz());

  *underline_col = s_cursor_mode ? (int8_t)s_digit_idx : -1;
}

void enc_ui_render_menu(char lines[4][22]) {
  for (uint8_t r = 0; r < 4; r++) lines[r][0] = 0;
  snprintf(lines[0], 22, "=== МЕНЮ CW %s ===", s_locked ? "[LOCK]" : "");

  // Показываем окно из 3 пунктов вокруг s_menu_idx (строки 1..3)
  uint8_t top = (s_menu_idx >= 3) ? (s_menu_idx - 2) : 0;
  for (uint8_t row = 0; row < 3; row++) {
    uint8_t idx = top + row;
    if (idx >= M_CW_COUNT) break;
    char mark = (idx == s_menu_idx) ? ((s_screen == UI_MENU_EDIT) ? '*' : '>') : ' ';
    switch (idx) {
      case M_CW_WPM:
        snprintf(lines[row + 1], 22, "%cСкорость: %u WPM", mark, (unsigned)keyer_wpm());
        break;
      case M_CW_TONE:
        snprintf(lines[row + 1], 22, "%cТон: %u Hz", mark, (unsigned)keyer_tone_hz());
        break;
      case M_CW_MODE:
        snprintf(lines[row + 1], 22, "%cРежим: %s", mark, key_mode_label(keyer_mode()));
        break;
      case M_CW_WEIGHT:
        snprintf(lines[row + 1], 22, "%cВес: %u%%", mark, (unsigned)hw_cfg.key_weight);
        break;
      case M_CW_BAND:
        snprintf(lines[row + 1], 22, "%cДиапаз: %s", mark, kQrpBands[s_band_idx].name);
        break;
      default: break;
    }
  }
}

