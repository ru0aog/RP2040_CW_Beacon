// ============================================================================
// src/modes/ifkp.cpp — мода IFKP (33 тона, 11.697 Гц, 500 мс, инкрементальный
// сдвиг (current_tone + delta) % 33, транслитерация кириллицы, RSID 1171).
// Неблокирующий Mode-контракт. Порт из ifkp_modem.cpp (RP2040_beacon).
// ============================================================================

#include "mode_iface.h"
#include "ifkp.h"
#include "../vfo/vfo_iface.h"
#include "../vfo/vfo.h"
#include "../diagnostics.h"
#include "../beacon_state.h"
#include "../disp/disp.h"
#include "../led.h"
#include "../ui/gui_status.h"

// ----------------------------------------------------------------------------
// Параметры IFKP
// ----------------------------------------------------------------------------
#define IFKP_NUMTONES      33
#define IFKP_STEP_MHZ      11697ULL      // 11.697 Гц, округлённый шаг сетки
#define IFKP_SYMBOL_US     256000UL      // 256 мс, 4096 отсчётов при 16 кГц
#define IFKP_MAX_MSG       128           // максимальная длина UTF-8 строки в байтах

static const ModeDesc s_desc = {
  .id              = MODE_IFKP,
  .ntones          = IFKP_NUMTONES,
  .step_mHz        = IFKP_STEP_MHZ,
  .symbol_us       = IFKP_SYMBOL_US,
  .narrowband      = true,
  .max_msg_len     = IFKP_MAX_MSG,
  .base_offset_mHz = -187152,       // -16 * 11.697 Гц — центр полосы
};

static const ModeDesc* ifkp_desc(void) { return &s_desc; }

// ----------------------------------------------------------------------------
// Состояние сеанса
// ----------------------------------------------------------------------------
static uint8_t  s_tones[IFKP_MAX_MSG * 6 + 1]; // +1 начальный опорный тон
static uint16_t s_total;
static uint16_t s_pos;
static uint64_t s_t0;
static bool     s_finished;
static uint8_t  s_current_tone;
static uint16_t s_msg_cp[IFKP_MAX_MSG + 1];
static uint8_t  s_tone_ci[IFKP_MAX_MSG * 6 + 1];
static uint8_t  s_cur_ci;
static uint8_t  s_printed_ci;

// ----------------------------------------------------------------------------
// Транслитерация UTF-8 кириллицы в ASCII-эквиваленты IFKP
// (вербатим из ifkp_modem.cpp, trans_utf8_to_ifkp_char)
// ----------------------------------------------------------------------------
static char trans_utf8_to_ifkp_char(uint16_t utf8_char) {
  if (utf8_char <= 0x7F) return (char)utf8_char;

  switch (utf8_char) {
    case 0xD090: case 0xD0B0: return 'A';
    case 0xD091: case 0xD0B1: return 'B';
    case 0xD092: case 0xD0B2: return 'W';
    case 0xD093: case 0xD0B3: return 'G';
    case 0xD094: case 0xD0B4: return 'D';
    case 0xD095: case 0xD0B5:
    case 0xD081: case 0xD191: return 'E';
    case 0xD096: case 0xD0B6: return 'V';
    case 0xD097: case 0xD0B7: return 'Z';
    case 0xD098: case 0xD0B8: return 'I';
    case 0xD099: case 0xD0B9: return 'J';
    case 0xD09A: case 0xD0BA: return 'K';
    case 0xD09B: case 0xD0BB: return 'L';
    case 0xD09C: case 0xD0BC: return 'M';
    case 0xD09D: case 0xD0BD: return 'N';
    case 0xD09E: case 0xD0BE: return 'O';
    case 0xD09F: case 0xD0BF: return 'P';
    case 0xD0A0: case 0xD180: return 'R';
    case 0xD0A1: case 0xD181: return 'S';
    case 0xD0A2: case 0xD182: return 'T';
    case 0xD0A3: case 0xD183: return 'U';
    case 0xD0A4: case 0xD184: return 'F';
    case 0xD0A5: case 0xD185: return 'H';
    case 0xD0A6: case 0xD186: return 'C';
    case 0xD0A7: case 0xD187: return 'X';
    case 0xD0A8: case 0xD188: return 'Q';
    case 0xD0A9: case 0xD189: return 'Y';
    case 0xD0AB: case 0xD18B: return 'Y';
    case 0xD0AC: case 0xD18C:
    case 0xD0AA: case 0xD18A: return 'X';
    case 0xD0AD: case 0xD18D: return 'E';
    case 0xD0AE: case 0xD18E: return 'U';
    case 0xD0AF: case 0xD18F: return 'A';
    default: return ' ';
  }
}

// ----------------------------------------------------------------------------
// Инкрементальный сдвиг: current_tone = (current_tone + delta) % 33
// ----------------------------------------------------------------------------
static void ifkp_push_delta(uint8_t delta, uint8_t* out, uint16_t* n) {
  s_current_tone = (uint8_t)((s_current_tone + delta) % IFKP_NUMTONES);
  if (*n < IFKP_MAX_MSG * 6) {
    s_tone_ci[*n] = s_cur_ci;
    out[(*n)++] = s_current_tone;
  }
}

// Кодирование одного ASCII-символа (таблица дельт из send_ifkp_char)
static void ifkp_send_char(char c, uint8_t* out, uint16_t* n) {
  if (c >= 'a' && c <= 'z') { ifkp_push_delta((c - 'a' + 1) + 1, out, n); }
  else if (c == '.') { ifkp_push_delta(27 + 1, out, n); }
  else if (c == ' ') { ifkp_push_delta(28 + 1, out, n); }
  else if (c >= 'A' && c <= 'Z') {
    ifkp_push_delta((c - 'A' + 1) + 1, out, n);
    ifkp_push_delta(29 + 1, out, n);
  }
  else if (c >= '1' && c <= '9') {
    ifkp_push_delta((c - '1' + 1) + 1, out, n);
    ifkp_push_delta(30 + 1, out, n);
  }
  else if (c == '0') {
    ifkp_push_delta(10 + 1, out, n);
    ifkp_push_delta(30 + 1, out, n);
  }
  else if (c == '\n') {
    ifkp_push_delta(28 + 1, out, n);
    ifkp_push_delta(30 + 1, out, n);
  }
  else if (c == '@') {
    ifkp_push_delta(0 + 1, out, n);
    ifkp_push_delta(29 + 1, out, n);
  }
  else if (c == ',') {
    ifkp_push_delta(27 + 1, out, n);
    ifkp_push_delta(29 + 1, out, n);
  }
  else if (c == '?') {
    ifkp_push_delta(28 + 1, out, n);
    ifkp_push_delta(29 + 1, out, n);
  }
  else if (c == '~') {
    ifkp_push_delta(0 + 1, out, n);
    ifkp_push_delta(30 + 1, out, n);
  }
  else if (c == '!') {
    ifkp_push_delta(11 + 1, out, n);
    ifkp_push_delta(30 + 1, out, n);
  }
  else if (c == '"') {
    ifkp_push_delta(12 + 1, out, n);
    ifkp_push_delta(30 + 1, out, n);
  }
  else if (c == '#') {
    ifkp_push_delta(13 + 1, out, n);
    ifkp_push_delta(30 + 1, out, n);
  }
  else if (c == '$') {
    ifkp_push_delta(14 + 1, out, n);
    ifkp_push_delta(30 + 1, out, n);
  }
  else if (c == '%') {
    ifkp_push_delta(15 + 1, out, n);
    ifkp_push_delta(30 + 1, out, n);
  }
  else if (c == '&') {
    ifkp_push_delta(16 + 1, out, n);
    ifkp_push_delta(30 + 1, out, n);
  }
  else if (c == '\'') {
    ifkp_push_delta(17 + 1, out, n);
    ifkp_push_delta(30 + 1, out, n);
  }
  else if (c == '(') {
    ifkp_push_delta(18 + 1, out, n);
    ifkp_push_delta(30 + 1, out, n);
  }
  else if (c == ')') {
    ifkp_push_delta(19 + 1, out, n);
    ifkp_push_delta(30 + 1, out, n);
  }
  else if (c == '*') {
    ifkp_push_delta(20 + 1, out, n);
    ifkp_push_delta(30 + 1, out, n);
  }
  else if (c == '+') {
    ifkp_push_delta(21 + 1, out, n);
    ifkp_push_delta(30 + 1, out, n);
  }
  else if (c == '-') {
    ifkp_push_delta(22 + 1, out, n);
    ifkp_push_delta(30 + 1, out, n);
  }
  else if (c == '/') {
    ifkp_push_delta(23 + 1, out, n);
    ifkp_push_delta(30 + 1, out, n);
  }
  else if (c == ':') {
    ifkp_push_delta(24 + 1, out, n);
    ifkp_push_delta(30 + 1, out, n);
  }
  else if (c == ';') {
    ifkp_push_delta(25 + 1, out, n);
    ifkp_push_delta(30 + 1, out, n);
  }
  else if (c == '<') {
    ifkp_push_delta(26 + 1, out, n);
    ifkp_push_delta(30 + 1, out, n);
  }
  else if (c == '>') {
    ifkp_push_delta(27 + 1, out, n);
    ifkp_push_delta(30 + 1, out, n);
  }
  else if (c == '=') {
    ifkp_push_delta(0 + 1, out, n);
    ifkp_push_delta(31 + 1, out, n);
  }
  else if (c == '[') {
    ifkp_push_delta(1 + 1, out, n);
    ifkp_push_delta(31 + 1, out, n);
  }
  else if (c == '\\') {
    ifkp_push_delta(2 + 1, out, n);
    ifkp_push_delta(31 + 1, out, n);
  }
  else if (c == ']') {
    ifkp_push_delta(3 + 1, out, n);
    ifkp_push_delta(31 + 1, out, n);
  }
  else if (c == '_') {
    ifkp_push_delta(5 + 1, out, n);
    ifkp_push_delta(31 + 1, out, n);
  }
  else if (c == '{') {
    ifkp_push_delta(6 + 1, out, n);
    ifkp_push_delta(31 + 1, out, n);
  }
  else if (c == '|') {
    ifkp_push_delta(7 + 1, out, n);
    ifkp_push_delta(31 + 1, out, n);
  }
  else if (c == '}') {
    ifkp_push_delta(8 + 1, out, n);
    ifkp_push_delta(31 + 1, out, n);
  }
  else if (c == '`') {
    ifkp_push_delta(9 + 1, out, n);
    ifkp_push_delta(31 + 1, out, n);
  }
  else if (c == '\xB1') {
    ifkp_push_delta(10 + 1, out, n);
    ifkp_push_delta(31 + 1, out, n);
  }
  else if (c == '\xF7') {
    ifkp_push_delta(11 + 1, out, n);
    ifkp_push_delta(31 + 1, out, n);
  }
  else if (c == '\xB0') {
    ifkp_push_delta(12 + 1, out, n);
    ifkp_push_delta(31 + 1, out, n);
  }
  else if (c == '\xD7') {
    ifkp_push_delta(13 + 1, out, n);
    ifkp_push_delta(31 + 1, out, n);
  }
  else if (c == '\xA3') {
    ifkp_push_delta(14 + 1, out, n);
    ifkp_push_delta(31 + 1, out, n);
  }
  else if (c == '\x7F') {
    ifkp_push_delta(28 + 1, out, n);
    ifkp_push_delta(31 + 1, out, n);
  }
}

// ----------------------------------------------------------------------------
// Кодирование: текст -> тоны (инкрементальный сдвиг)
// ----------------------------------------------------------------------------
static uint16_t ifkp_encode(const char* msg, uint8_t* tones, uint16_t buf_size) {
  (void)tones;
  (void)buf_size;

  s_total = 0;
  s_current_tone = 0;

  if (!msg || !*msg) return 0;

  // Ограничиваем длину исходной UTF-8 строки.
  uint16_t msg_len = 0;
  while (msg_len <= IFKP_MAX_MSG && msg[msg_len] != '\0') {
    msg_len++;
  }

  if (msg_len == 0 || msg_len > IFKP_MAX_MSG) {
    return 0;
  }

  uint16_t n = 0;
  static uint8_t out[IFKP_MAX_MSG * 6];
  uint8_t cp_cnt = 1;
  s_msg_cp[0] = 0;

  for (uint16_t i = 0; i < msg_len; i++) {
    uint8_t b1 = (uint8_t)msg[i];
    char clean_ascii = ' ';
    uint16_t ucp = b1;

    if ((b1 == 0xD0 || b1 == 0xD1) && (i + 1) < msg_len) {
      uint8_t b2 = (uint8_t)msg[++i];
      uint16_t combined = ((uint16_t)b1 << 8) | b2;
      ucp = ((uint16_t)(b1 & 0x1F) << 6) | (b2 & 0x3F);
      clean_ascii = trans_utf8_to_ifkp_char(combined);
    } else if (b1 <= 0x7F) {
      clean_ascii = trans_utf8_to_ifkp_char(b1);
    }

    s_msg_cp[cp_cnt] = ucp;
    s_cur_ci = cp_cnt++;
    ifkp_send_char(clean_ascii, out, &n);
  }

  // Копируем сформированную последовательность абсолютных номеров тонов.
  for (uint16_t i = 0; i < n; i++) {
    s_tones[i] = out[i];
  }

  s_total = n;
  return s_total;
}

// ----------------------------------------------------------------------------
// Сервис: выдать тон по абсолютному расписанию
// ----------------------------------------------------------------------------
// ----------------------------------------------------------------------------
// Сервис: выдать тон по абсолютному расписанию
// ----------------------------------------------------------------------------
static bool ifkp_service(void) {
  if (s_finished) return true;

  uint64_t now = time_us_64();
  uint64_t t_slot = s_t0 + (uint64_t)s_pos * IFKP_SYMBOL_US;

  if (now < t_slot) return true;

  // s_pos указывает на следующий тон.

  // Последний тон уже выдержан полный интервал.
  if (s_pos >= s_total) {
    s_finished = true;
    vfo_key(false);
    led_tx(false);

    if (Serial) Serial.println(F("[IFKP] TX complete"));
    disp_putc('\n');
    return true;
  }

  if (!vfo_tone(s_tones[s_pos])) {
    diag_event(EV_TX_ABORT, TX_STOP_VFO_ERROR);

    s_finished = true;
    vfo_key(false);
    led_tx(false);

    return false;
  }

  uint8_t ci = s_tone_ci[s_pos];
  uint16_t cp = (ci != s_printed_ci) ? s_msg_cp[ci] : 0;
  s_printed_ci = ci;
  gui_status_set_char(cp, s_pos, s_total);
  led_tx(true);
  s_pos++;
  // Последний тон удерживается до следующего слота.
  return true;
}

static void ifkp_start(uint64_t t0_us) {
  s_t0 = t0_us;
  s_pos = 0;
  s_printed_ci = 0;
  s_finished = (s_total == 0);

  if (s_finished) {
    vfo_key(false);
    led_tx(false);
    return;
  }

  // Включаем VFO: vfo_tone() требует состояния s_keyed.
  vfo_key(true);

  // Сразу задаём первый информационный тон.
  if (!vfo_tone(s_tones[0])) {
    diag_event(EV_TX_ABORT, TX_STOP_VFO_ERROR);
    s_finished = true;
    vfo_key(false);
    led_tx(false);
    return;
  }

  // Первый тон уже установлен. Следующий — в слоте №1.
  uint8_t ci0 = s_tone_ci[0];
  s_printed_ci = ci0;
  gui_status_set_char(ci0 ? s_msg_cp[ci0] : 0, 0, s_total);
  s_pos = 1;
  led_tx(true);
  disp_putc('>');
}

static void ifkp_abort(void) {
  s_finished = true;
  s_pos = s_total;

  vfo_key(false);
  led_tx(false);

  if (Serial) Serial.println(F("[IFKP] TX aborted"));
  disp_putc('\n');
}

static bool ifkp_is_finished(void) { return s_finished; }

bool ifkp_load_message(const char* msg) {
  return ifkp_encode(msg, nullptr, 0) > 0;
}

static const Mode s_ifkp = {
  .desc        = ifkp_desc,
  .encode      = ifkp_encode,
  .start       = ifkp_start,
  .service     = ifkp_service,
  .abort       = ifkp_abort,
  .is_finished = ifkp_is_finished,
};

const Mode* mode_ifkp(void) { return &s_ifkp; }

