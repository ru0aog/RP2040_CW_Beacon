// ============================================================================
// src/modes/thor.cpp — режимы THOR 11/8 (18 тонов).
// THOR 11: 10.7666015625 Гц, 92879 мкс; THOR 8: 15.625 Гц, 128000 мкс.
// FEC K=7, перемежитель 4×10, IFK+ +2.
// Преамбула 16 символов, START/END и FLUSH по схеме fldigi.
// Неблокирующий Mode-контракт. Порт из thor_modem.cpp (RP2040_beacon).
// ============================================================================

#include "mode_iface.h"
#include "thor.h"
#include "mfsk_engine.h"
#include "../vfo/vfo_iface.h"
#include "../vfo/vfo.h"
#include "../diagnostics.h"
#include "../beacon_state.h"
#include "../disp/disp.h"
#include "../led.h"
#include "../ui/gui_status.h"

// ----------------------------------------------------------------------------
// Общие параметры THOR 8/11
// ----------------------------------------------------------------------------
#define THOR_NUMTONES      18
#define THOR_PREAMBLE_SYMBOLS 16
#define THOR_FLUSH_CHARS       4
#define THOR_MAX_MSG       128

#define THOR_POLY1         0x6d
#define THOR_POLY2         0x4f
#define THOR_IL_SIZE       4
#define THOR_IL_DEPTH      10

// THOR 11: 10.7666015625 Гц, 92879 мкс, RSID 143
#define THOR11_STEP_MHZ    10767ULL     // round(11025/1024 * 1000)
#define THOR11_SYMBOL_US   92879UL

// THOR 8: 15.625 Гц, 128000 мкс, RSID 86
#define THOR8_STEP_MHZ     15625ULL     // 8000*2/1024
#define THOR8_SYMBOL_US    128000UL

static ModeDesc s_desc_thor11 = {
  .id              = MODE_THOR,
  .ntones          = THOR_NUMTONES,
  .step_mHz        = THOR11_STEP_MHZ,
  .symbol_us       = THOR11_SYMBOL_US,
  .narrowband      = true,          // дизер выключен (как mfsk_tx_begin в оригинале)
  .max_msg_len     = THOR_MAX_MSG,
  .base_offset_mHz = -91516,       // -8.5 * 10.7666 Гц — центр полосы
};

void thor_set_submode(uint32_t submode) {
  switch (submode) {
    case 4:
      s_desc_thor11.step_mHz = 3906ULL;  s_desc_thor11.symbol_us = 256000UL;
      s_desc_thor11.base_offset_mHz = -33201;  s_desc_thor11.narrowband = true;  break;
    case 5:
      s_desc_thor11.step_mHz = 5383ULL;  s_desc_thor11.symbol_us = 185760UL;
      s_desc_thor11.base_offset_mHz = -45756;  s_desc_thor11.narrowband = true;  break;
    case 8:
      s_desc_thor11.step_mHz = 7812ULL;  s_desc_thor11.symbol_us = 128000UL;
      s_desc_thor11.base_offset_mHz = -66402;  s_desc_thor11.narrowband = true;  break;
    case 16:
      s_desc_thor11.step_mHz = 15625ULL; s_desc_thor11.symbol_us = 64000UL;
      s_desc_thor11.base_offset_mHz = -132812; s_desc_thor11.narrowband = false; break;
    case 22:
      s_desc_thor11.step_mHz = 21533ULL; s_desc_thor11.symbol_us = 46440UL;
      s_desc_thor11.base_offset_mHz = -183031; s_desc_thor11.narrowband = false; break;
    case 11:
    default:
      s_desc_thor11.step_mHz = THOR11_STEP_MHZ; s_desc_thor11.symbol_us = THOR11_SYMBOL_US;
      s_desc_thor11.base_offset_mHz = -91516;   s_desc_thor11.narrowband = true;  break;
  }
}

static const ModeDesc s_desc_thor8 = {
  .id              = MODE_THOR8,
  .ntones          = THOR_NUMTONES,
  .step_mHz        = THOR8_STEP_MHZ,
  .symbol_us       = THOR8_SYMBOL_US,
  .narrowband      = true,          // дизер выключен (как mfsk_tx_begin в оригинале)
  .max_msg_len     = THOR_MAX_MSG,
  .base_offset_mHz = -132812,      // -8.5 * 15.625 Гц — центр полосы
};

static const ModeDesc* thor_desc(void)  { return &s_desc_thor11; }
static const ModeDesc* thor8_desc(void) { return &s_desc_thor8; }

// ----------------------------------------------------------------------------
// Состояние сеанса
// ----------------------------------------------------------------------------
static uint8_t  s_tones[THOR_MAX_MSG * 24];
static uint16_t s_total;
static uint16_t s_pos;
static uint64_t s_t0;
static bool     s_finished;
static uint8_t  s_prevtone;
static uint16_t s_msg_cp[THOR_MAX_MSG + 1];
static uint8_t  s_tone_ci[THOR_MAX_MSG * 24];
static uint8_t  s_cur_ci;
static uint8_t  s_printed_ci;

// ----------------------------------------------------------------------------
// FEC: свёрточный код K=7 + перемежитель 4×10
// ----------------------------------------------------------------------------
static uint32_t enc_shreg = 0;
static uint8_t  il_table[THOR_IL_DEPTH * THOR_IL_SIZE * THOR_IL_SIZE];
static uint32_t fec_bitshreg = 0;
static int      fec_bitstate = 0;

static inline uint8_t* il_tab(int i, int j, int k) {
  return &il_table[(THOR_IL_SIZE * THOR_IL_SIZE * i) + (THOR_IL_SIZE * j) + k];
}

static void il_symbols(uint8_t* psyms) {
  for (int k = 0; k < THOR_IL_DEPTH; k++) {
    for (int i = 0; i < THOR_IL_SIZE; i++)
      for (int j = 0; j < THOR_IL_SIZE - 1; j++)
        *il_tab(k, i, j) = *il_tab(k, i, j + 1);
    for (int i = 0; i < THOR_IL_SIZE; i++)
      *il_tab(k, i, THOR_IL_SIZE - 1) = psyms[i];
    for (int i = 0; i < THOR_IL_SIZE; i++)
      psyms[i] = *il_tab(k, i, THOR_IL_SIZE - i - 1);
  }
}

static void il_bits(uint32_t* pbits) {
  uint8_t syms[THOR_IL_SIZE];
  for (int i = 0; i < THOR_IL_SIZE; i++)
    syms[i] = (uint8_t)((*pbits >> (THOR_IL_SIZE - i - 1)) & 1u);
  il_symbols(syms);
  uint32_t v = 0;
  for (int i = 0; i < THOR_IL_SIZE; i++) v = (v << 1) | syms[i];
  *pbits = v;
}

static void fec_reset() {
  enc_shreg = 0;
  memset(il_table, 0, sizeof(il_table));
  fec_bitshreg = 0;
  fec_bitstate = 0;
}

static inline uint8_t thor_encode_bit(uint8_t bit) {
  enc_shreg = (enc_shreg << 1) | (bit & 1u);
  uint8_t o0 = (uint8_t)__builtin_parity(enc_shreg & THOR_POLY1);
  uint8_t o1 = (uint8_t)__builtin_parity(enc_shreg & THOR_POLY2);
  return (uint8_t)(o0 | (o1 << 1));
}

// Выдача 4-битного символа после перемежителя: IFK+ +2, тон → s_tones[]
static bool thor_emit_sym(uint8_t sym, uint8_t* out, uint16_t* n) {
  if (*n >= THOR_MAX_MSG * 24)
    return false;

  uint8_t tone = (uint8_t)((s_prevtone + sym + 2) % THOR_NUMTONES);
  s_prevtone = tone;
  s_tone_ci[*n] = s_cur_ci;
  out[(*n)++] = tone;
  return true;
}

static bool fec_send_bit(uint8_t bit, uint8_t* out, uint16_t* n) {
  uint8_t data = thor_encode_bit(bit);
  for (int i = 0; i < 2; i++) {
    fec_bitshreg = (fec_bitshreg << 1) | ((data >> i) & 1u);
    fec_bitstate++;
    if (fec_bitstate == THOR_IL_SIZE) {
      il_bits(&fec_bitshreg);
      if (!thor_emit_sym((uint8_t)(fec_bitshreg & 0x0F), out, n))
        return false;

      fec_bitstate = 0;
      fec_bitshreg = 0;
    }
  }
  return true;
}

static bool fec_send_code(const char* code, uint8_t* out, uint16_t* n) {
  while (*code) if (!fec_send_bit((uint8_t)(*code++ - '0'), out, n)) return false;
  return true;
}

// thorvarienc: sec=0 → mfsk_varicode[c], sec=1 → thor_varicode[c-' ']
static const char* thorvarienc(uint8_t c, int sec) {
  if (sec == 1 && c >= ' ' && c <= 'z') return thor_varicode[c - ' '];
  return mfsk_varicode[c];
}

static bool thor_send_coded(uint8_t c, int sec, uint8_t* out, uint16_t* n) {
  return fec_send_code(thorvarienc(c, sec), out, n);
}

// Общий энкодер для THOR 8/11 (разница только в symbol_us и numtones)
static uint16_t thor_encode_common(const char* msg,
                                   uint8_t* tones,
                                   uint16_t buf_size) {
  if (!msg || !*msg)
    return 0;

  if (strlen(msg) > THOR_MAX_MSG)
    return 0;

  (void)tones;
  (void)buf_size;

  s_total = 0;
  fec_reset();
  s_prevtone = 0;
  s_msg_cp[0] = 0;
  s_cur_ci = 0;

  uint16_t n = 0;
  static uint8_t out[THOR_MAX_MSG * 24];

  // ----------------------------------------------------------
  // PREAMBLE:
  // 16 прямых нулевых символов IFK+.
  // В FEC и перемежитель эти символы не поступают.
  // ----------------------------------------------------------
  for (int i = 0; i < THOR_PREAMBLE_SYMBOLS; i++) {
    if (!thor_emit_sym(0, out, &n))
      return 0;
  }

  // Один кодированный NUL — sendidle().
  if (!thor_send_coded(0, 0, out, &n))
    return 0;

  // ----------------------------------------------------------
  // START: CR STX CR
  // ----------------------------------------------------------
  if (!thor_send_coded('\r', 0, out, &n))
    return 0;

  if (!thor_send_coded(2, 0, out, &n))
    return 0;

  if (!thor_send_coded('\r', 0, out, &n))
    return 0;

  // ----------------------------------------------------------
  // DATA
  // ----------------------------------------------------------
  uint8_t cp_cnt = 1;
  for (const char* p = msg; *p; ) {
    uint8_t b1 = (uint8_t)*p++;
    uint16_t ucp = b1;
    if ((b1 == 0xD0 || b1 == 0xD1) && *p) {
      uint8_t b2 = (uint8_t)*p++;
      ucp = ((uint16_t)(b1 & 0x1F) << 6) | (b2 & 0x3F);
      s_msg_cp[cp_cnt] = ucp;
      s_cur_ci = cp_cnt++;
      if (!thor_send_coded(b1, 0, out, &n)) return 0;
      if (!thor_send_coded(b2, 0, out, &n)) return 0;
    } else {
      s_msg_cp[cp_cnt] = ucp;
      s_cur_ci = cp_cnt++;
      if (!thor_send_coded(b1, 0, out, &n)) return 0;
    }
  }
  s_cur_ci = 0;

  // ----------------------------------------------------------
  // END: CR EOT CR
  // ----------------------------------------------------------
  if (!thor_send_coded('\r', 0, out, &n))
    return 0;

  if (!thor_send_coded(4, 0, out, &n))
    return 0;

  if (!thor_send_coded('\r', 0, out, &n))
    return 0;

  // ----------------------------------------------------------
  // FLUSH: четыре кодированных NUL
  // ----------------------------------------------------------
  for (int i = 0; i < THOR_FLUSH_CHARS; i++) {
    if (!thor_send_coded(0, 0, out, &n))
      return 0;
  }

  // ----------------------------------------------------------
  // Сохранение последовательности тонов
  // ----------------------------------------------------------
  if (n > sizeof(s_tones))
    return 0;

  memcpy(s_tones, out, n);
  s_total = n;

  return s_total;
}

static uint16_t thor_encode(const char* msg, uint8_t* tones, uint16_t buf_size) {
  return thor_encode_common(msg, tones, buf_size);
}

static uint16_t thor8_encode(const char* msg, uint8_t* tones, uint16_t buf_size) {
  return thor_encode_common(msg, tones, buf_size);
}

// ----------------------------------------------------------------------------
// Сервис: выдать тон по абсолютному расписанию
// ----------------------------------------------------------------------------
// Общий сервис: symbol_us передаётся из desc активной моды
static bool thor_service_common(uint32_t symbol_us) {
  if (s_finished) return true;
  uint64_t now = time_us_64();
  uint64_t t_slot = s_t0 + (uint64_t)s_pos * symbol_us;
  if (now < t_slot) return true;

  if (s_pos >= s_total) {
    s_finished = true;
    vfo_key(false);
    led_tx(false);
    if (Serial) Serial.println(F("[THOR] TX complete"));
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
  // Не завершаем передачу здесь:
  // последний тон должен прозвучать полный symbol_us.
  // Завершение произойдёт в начале следующего вызова service(),
  // после наступления следующего временного слота.
  return true;
}

static bool thor_service(void)  { return thor_service_common(s_desc_thor11.symbol_us); }
static bool thor8_service(void) { return thor_service_common(THOR8_SYMBOL_US); }

static void thor_start_common(uint64_t t0_us) {
  s_t0 = t0_us;
  s_pos = 0;
  s_printed_ci = 0;
  s_finished = (s_total == 0);
  if (!s_finished) gui_status_set_char(0, 0, s_total);
  vfo_key(true);
  led_tx(true);
  disp_putc('>');
}

static void thor_start(uint64_t t0_us)  { thor_start_common(t0_us); }
static void thor8_start(uint64_t t0_us) { thor_start_common(t0_us); }

static void thor_abort(void) {
  s_finished = true;
  s_pos = s_total;
  vfo_key(false);
  led_tx(false);
  if (Serial) Serial.println(F("\" (abort)"));
  disp_putc('\n');
}

static bool thor_is_finished(void) { return s_finished; }

bool thor_load_message(const char* msg) {
  if (!msg || !*msg) return false;
  return thor_encode(msg, nullptr, 0) > 0;
}

bool thor8_load_message(const char* msg) {
  if (!msg || !*msg) return false;
  return thor8_encode(msg, nullptr, 0) > 0;
}

static const Mode s_thor = {
  .desc        = thor_desc,
  .encode      = thor_encode,
  .start       = thor_start,
  .service     = thor_service,
  .abort       = thor_abort,
  .is_finished = thor_is_finished,
};

static const Mode s_thor8 = {
  .desc        = thor8_desc,
  .encode      = thor8_encode,
  .start       = thor8_start,
  .service     = thor8_service,
  .abort       = thor_abort,
  .is_finished = thor_is_finished,
};

const Mode* mode_thor(void)  { return &s_thor; }
const Mode* mode_thor8(void) { return &s_thor8; }

