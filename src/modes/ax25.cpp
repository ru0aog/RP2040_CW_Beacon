// ============================================================================
// src/modes/ax25.cpp — мода AX.25 300 бод (AFSK Bell 202 / NRZI / HDLC)
// Порт ax25_modem.cpp из RP2040_beacon: блокирующий цикл -> неблокирующий
// service() по абсолютному расписанию t0 + floor(k * 10000/3) мкс.
// ============================================================================

#include "mode_iface.h"
#include "ax25.h"
#include "../vfo/vfo_iface.h"
#include "../vfo/vfo.h"
#include "../diagnostics.h"
#include "../beacon_state.h"
#include "../disp/disp.h"
#include "../led.h"
#include "../ui/gui_status.h"
#include "../storage/config_parser.h"   // hw_cfg, tx_cfg

// ----------------------------------------------------------------------------
// Параметры AX.25
// ----------------------------------------------------------------------------
#define AX25_SHIFT_HZ       200
#define AX25_HALF_SHIFT     (AX25_SHIFT_HZ / 2)
#define AX25_BAUD           300
#define AX25_BIT_US_NUM     10000ULL
#define AX25_BIT_US_DEN     3ULL

#define AX25_MAX_PAYLOAD    256
#define AX25_MAX_BITS       (AX25_MAX_PAYLOAD * 10 + 512)  // запас на флаги/stuffing

// ----------------------------------------------------------------------------
// Состояние сеанса
// ----------------------------------------------------------------------------
static uint8_t  s_bits[AX25_MAX_BITS];   // 1 = mark, 0 = space (после NRZI)
static uint16_t s_total;                 // всего битов
static uint16_t s_pos;                   // текущий бит
static uint64_t s_t0;                    // время старта, мкс
static bool     s_finished;
static bool     s_tone_state;            // текущий тон (true = mark)
static bool     s_inverted;
static uint16_t s_msg_cp[AX25_MAX_PAYLOAD + 1];
static uint16_t s_bit_ci[AX25_MAX_BITS];
static uint16_t s_cur_ci;
static uint16_t s_printed_ci;

// ----------------------------------------------------------------------------
static const ModeDesc s_desc = {
  .id              = MODE_AX25,
  .ntones          = 2,                  // mark + space
  .step_mHz        = 200000ULL,          // 200 Гц в мГц
  .symbol_us       = 3333,               // 300 бод: 3333.33 мкс
  .narrowband      = false,
  .max_msg_len     = AX25_MAX_PAYLOAD,
  .base_offset_mHz = 0,
};

static const ModeDesc* ax25_desc(void) { return &s_desc; }

// ----------------------------------------------------------------------------
// CRC-16/X.25 (reflected 0x8408, init 0xFFFF, final XOR 0xFFFF)
// ----------------------------------------------------------------------------
static uint16_t ax25_fcs_update(uint16_t fcs, uint8_t b) {
  fcs ^= b;
  for (int i = 0; i < 8; ++i) {
    if (fcs & 1u) fcs = (uint16_t)((fcs >> 1) ^ 0x8408u);
    else          fcs = (uint16_t)(fcs >> 1);
  }
  return fcs;
}

// ----------------------------------------------------------------------------
// HDLC: bit stuffing, NRZI, упаковка в s_bits[]
// ----------------------------------------------------------------------------
static uint16_t s_n;         // текущий индекс в s_bits
static uint8_t  s_ones;      // счётчик последовательных единиц
static bool     s_nrzi_mark; // текущее состояние NRZI (true = mark)

static void ax25_push_bit(uint8_t bit) {
  if (s_n >= AX25_MAX_BITS) return;
  // NRZI: 1 — тон не меняется, 0 — переключается
  if (bit == 0) s_nrzi_mark = !s_nrzi_mark;
  s_bit_ci[s_n] = s_cur_ci;
  s_bits[s_n++] = s_nrzi_mark ? 1 : 0;
}

static void ax25_put_byte_raw(uint8_t b) {
  for (int i = 0; i < 8; ++i) ax25_push_bit((b >> i) & 1u);
}

static void ax25_put_byte(uint8_t b, uint16_t* fcs) {
  if (fcs) *fcs = ax25_fcs_update(*fcs, b);
  for (int i = 0; i < 8; ++i) {
    uint8_t bit = (b >> i) & 1u;
    ax25_push_bit(bit);
    if (bit != 0) {
      if (++s_ones == 5) { ax25_push_bit(0); s_ones = 0; }
    } else {
      s_ones = 0;
    }
  }
}

static void ax25_put_addr(const char* call, uint8_t ssid, bool last, uint16_t* fcs) {
  if (!call) return;
  size_t len = strlen(call);
  if (len > 6) len = 6;
  for (int i = 0; i < 6; ++i) {
    char c = (i < (int)len) ? call[i] : ' ';
    c = (char)toupper((unsigned char)c);
    ax25_put_byte((uint8_t)((uint8_t)c << 1), fcs);
  }
  ax25_put_byte((uint8_t)(0x60u | ((ssid & 0x0Fu) << 1) | (last ? 0x01u : 0x00u)), fcs);
}

// ----------------------------------------------------------------------------
// Кодирование: payload -> битовая последовательность (NRZI уже применён)
// ----------------------------------------------------------------------------
static uint16_t ax25_encode(const char* msg, uint8_t* tones, uint16_t buf_size) {
  (void)tones; (void)buf_size;
  s_n = 0;
  s_ones = 0;
  s_nrzi_mark = true;
  s_msg_cp[0] = 0;
  s_cur_ci = 0;

  // Преамбула: 30 флагов 0x7E (txdelay по умолчанию)
  for (int i = 0; i < 30; ++i) ax25_put_byte_raw(0x7E);

  // Адреса: dest (APRS, SSID из hw_cfg), src (tx_cfg.callsign, SSID 0)
  uint16_t fcs = 0xFFFF;
  ax25_put_addr(hw_cfg.ax25_dest_call.length() ? hw_cfg.ax25_dest_call.c_str() : "APRS",
                hw_cfg.ax25_dest_ssid, false, &fcs);
  ax25_put_addr(tx_cfg.callsign.c_str(), 0, true, &fcs);

  // Control = 0x03 (UI), PID = 0xF0
  ax25_put_byte(0x03, &fcs);
  ax25_put_byte(0xF0, &fcs);

  // Info
  size_t len = strlen(msg);
  if (len > AX25_MAX_PAYLOAD) len = AX25_MAX_PAYLOAD;
  uint16_t cp_cnt = 1;
  for (size_t i = 0; i < len; ) {
    uint8_t b1 = (uint8_t)msg[i++];
    uint16_t ucp = b1;
    if ((b1 == 0xD0 || b1 == 0xD1) && i < len) {
      uint8_t b2 = (uint8_t)msg[i++];
      ucp = ((uint16_t)(b1 & 0x1F) << 6) | (b2 & 0x3F);
      s_msg_cp[cp_cnt] = ucp;
      s_cur_ci = cp_cnt++;
      ax25_put_byte(b1, &fcs);
      ax25_put_byte(b2, &fcs);
    } else {
      s_msg_cp[cp_cnt] = ucp;
      s_cur_ci = cp_cnt++;
      ax25_put_byte(b1, &fcs);
    }
  }
  s_cur_ci = 0;

  // FCS (CRC-16/X.25), младший байт первым, final XOR 0xFFFF.
  // Сами байты FCS в CRC не входят — передаём nullptr.
  uint16_t fcs_out = fcs ^ 0xFFFFu;
  ax25_put_byte((uint8_t)(fcs_out & 0xFFu), nullptr);
  ax25_put_byte((uint8_t)((fcs_out >> 8) & 0xFFu), nullptr);

  // Завершающие флаги
  ax25_put_byte_raw(0x7E);
  ax25_put_byte_raw(0x7E);

  s_total = s_n;
  return s_n;
}

// ----------------------------------------------------------------------------
// Сервис: выдать бит по абсолютному расписанию
// ----------------------------------------------------------------------------
static bool ax25_service(void) {
  if (s_finished) return true;

  uint64_t now = time_us_64();
  // t_slot = t0 + floor(pos * 10000 / 3)
  uint64_t t_slot = s_t0 + ((uint64_t)s_pos * AX25_BIT_US_NUM) / AX25_BIT_US_DEN;
  if (now < t_slot) return true;  // слот ещё не наступил

  if (s_pos >= s_total) {
    s_finished = true;
    vfo_key(false);
    led_tx(false);
    if (Serial) Serial.println('"');
    disp_putc('\n');
    return true;
  }

  bool mark = s_bits[s_pos] != 0;
  if (mark != s_tone_state) {
    // Переключение тона: 0 = mark, 1 = space (или инверсно)
    uint8_t tone = mark ? (s_inverted ? 1 : 0) : (s_inverted ? 0 : 1);
    if (!vfo_tone(tone)) {
      diag_event(EV_TX_ABORT, TX_STOP_VFO_ERROR);
      led_tx(false);
      return false;
    }
    s_tone_state = mark;
    led_tx(mark);
  }
  uint16_t ci = s_bit_ci[s_pos];
  uint16_t cp = (ci != s_printed_ci) ? s_msg_cp[ci] : 0;
  s_printed_ci = ci;
  gui_status_set_char(cp, s_pos, s_total);
  s_pos++;
  return true;
}

static void ax25_start(uint64_t t0_us) {
  s_t0 = t0_us;
  s_pos = 0;
  s_printed_ci = 0;
  s_finished = (s_total == 0);
  s_tone_state = true;  // стартуем с mark
  if (!s_finished) gui_status_set_char(0, 0, s_total);
  vfo_key(true);
  led_tx(true);
  disp_putc('>');
}

static void ax25_abort(void) {
  s_finished = true;
  vfo_key(false);
  led_tx(false);
  if (Serial) Serial.println(F("\" (abort)"));
  disp_putc('\n');
}

static bool ax25_is_finished(void) { return s_finished; }

// ----------------------------------------------------------------------------
// Внешний стык: загрузка сообщения и подготовка частот
// ----------------------------------------------------------------------------
bool ax25_load_message(const char* payload) {
  if (!payload || !*payload) return false;
  if (ax25_encode(payload, nullptr, 0) == 0) return false;
  for (const char* p = payload; *p; p++) disp_putc(*p);
  return true;
}

void ax25_prepare_frequencies(uint32_t center_hz, bool invert) {
  s_inverted = invert;
  // Сетка из двух тонов: mark = center - 100, space = center + 100
  uint64_t mark_mHz = (uint64_t)(center_hz - AX25_HALF_SHIFT) * 1000ULL;
  vfo_prepare_grid(mark_mHz, (uint64_t)AX25_SHIFT_HZ * 1000ULL, 2, false);
}

// ----------------------------------------------------------------------------
static const Mode s_ax25 = {
  .desc        = ax25_desc,
  .encode      = ax25_encode,
  .start       = ax25_start,
  .service     = ax25_service,
  .abort       = ax25_abort,
  .is_finished = ax25_is_finished,
};

const Mode* mode_ax25(void) { return &s_ax25; }

