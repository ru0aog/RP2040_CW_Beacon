// ============================================================================
// src/modes/mfsk16.cpp — мода MFSK16 (16 тонов, 15.625 Гц, 64 мс, FEC K=7,
// перемежитель 4×10, Gray, преамбула 107 + preamble/3, CR STX CR, CR EOT CR,
// flush). Неблокирующий Mode-контракт. Порт из thor_modem.cpp (RP2040_beacon).
// ============================================================================

#include "mode_iface.h"
#include "mfsk16.h"
#include "mfsk_engine.h"
#include "../vfo/vfo_iface.h"
#include "../vfo/vfo.h"
#include "../diagnostics.h"
#include "../beacon_state.h"
#include "../disp/disp.h"
#include "../led.h"
#include "../ui/gui_status.h"

// ----------------------------------------------------------------------------
// Параметры MFSK16
// ----------------------------------------------------------------------------
#define MFSK16_NUMTONES      16
#define MFSK16_STEP_MHZ      15625ULL     // 15.625 Гц
#define MFSK16_SYMBOL_US     64000UL
#define MFSK16_PREAMBLE      107
#define MFSK16_MAX_MSG       128          // 128 × ~20 тонов (FEC+перемежитель) ~ 2560

#define MFSK16_K             7
#define MFSK16_POLY1         0x6d
#define MFSK16_POLY2         0x4f
#define MFSK16_IL_SIZE       4
#define MFSK16_IL_DEPTH      10

static const ModeDesc s_desc = {
  .id              = MODE_MFSK16,
  .ntones          = MFSK16_NUMTONES,
  .step_mHz        = MFSK16_STEP_MHZ,
  .symbol_us       = MFSK16_SYMBOL_US,
  .narrowband      = false,         // MASH нужен: step даёт разнос тонов
  .max_msg_len     = MFSK16_MAX_MSG,
  .base_offset_mHz = -117187,       // -7.5 * 15.625 Гц — центр полосы
};

static const ModeDesc* mfsk16_desc(void) { return &s_desc; }

// ----------------------------------------------------------------------------
// Состояние сеанса
// ----------------------------------------------------------------------------
static uint8_t  s_tones[MFSK16_MAX_MSG * 24];  // запас: ~20 тонов/символ
static uint16_t s_total;
static uint16_t s_pos;
static uint64_t s_t0;
static bool     s_finished;
static uint16_t s_msg_cp[MFSK16_MAX_MSG + 1];
static uint8_t  s_tone_ci[MFSK16_MAX_MSG * 24];
static uint8_t  s_cur_ci;
static uint8_t  s_printed_ci;

// ----------------------------------------------------------------------------
// FEC: свёрточный код K=7 (0x6d, 0x4f) + перемежитель 4×10
// ----------------------------------------------------------------------------
static uint32_t enc_shreg = 0;
static uint8_t  il_table[MFSK16_IL_DEPTH * MFSK16_IL_SIZE * MFSK16_IL_SIZE];
static uint32_t fec_bitshreg = 0;
static int      fec_bitstate = 0;

static inline uint8_t mfsk16_grayencode(uint8_t data) {
  uint8_t bits = data;
  for (int i = 1; i < 8; i++) bits ^= (uint8_t)(data >> i);
  return bits;
}

static inline uint8_t* il_tab(int i, int j, int k) {
  return &il_table[(MFSK16_IL_SIZE * MFSK16_IL_SIZE * i) + (MFSK16_IL_SIZE * j) + k];
}

static void il_symbols(uint8_t* psyms) {
  for (int k = 0; k < MFSK16_IL_DEPTH; k++) {
    for (int i = 0; i < MFSK16_IL_SIZE; i++)
      for (int j = 0; j < MFSK16_IL_SIZE - 1; j++)
        *il_tab(k, i, j) = *il_tab(k, i, j + 1);
    for (int i = 0; i < MFSK16_IL_SIZE; i++)
      *il_tab(k, i, MFSK16_IL_SIZE - 1) = psyms[i];
    for (int i = 0; i < MFSK16_IL_SIZE; i++)
      psyms[i] = *il_tab(k, i, MFSK16_IL_SIZE - i - 1);
  }
}

static void il_bits(uint32_t* pbits) {
  uint8_t syms[MFSK16_IL_SIZE];
  for (int i = 0; i < MFSK16_IL_SIZE; i++)
    syms[i] = (uint8_t)((*pbits >> (MFSK16_IL_SIZE - i - 1)) & 1u);
  il_symbols(syms);
  uint32_t v = 0;
  for (int i = 0; i < MFSK16_IL_SIZE; i++) v = (v << 1) | syms[i];
  *pbits = v;
}

static void fec_reset() {
  enc_shreg = 0;
  memset(il_table, 0, sizeof(il_table));
  fec_bitshreg = 0;
  fec_bitstate = 0;
}

static inline uint8_t mfsk16_encode_bit(uint8_t bit) {
  enc_shreg = (enc_shreg << 1) | (bit & 1u);
  uint8_t o0 = (uint8_t)__builtin_parity(enc_shreg & MFSK16_POLY1);
  uint8_t o1 = (uint8_t)__builtin_parity(enc_shreg & MFSK16_POLY2);
  return (uint8_t)(o0 | (o1 << 1));
}

static bool fec_send_bit(uint8_t bit, uint8_t* out, uint16_t* n) {
  uint8_t data = mfsk16_encode_bit(bit);
  for (int i = 0; i < 2; i++) {
    fec_bitshreg = (fec_bitshreg << 1) | ((data >> i) & 1u);
    fec_bitstate++;
    if (fec_bitstate == MFSK16_IL_SIZE) {
      il_bits(&fec_bitshreg);
      if (*n < MFSK16_MAX_MSG * 24) {
        s_tone_ci[*n] = s_cur_ci;
        out[(*n)++] = (uint8_t)(fec_bitshreg & 0x0F);
      }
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

// ----------------------------------------------------------------------------
// Кодирование: текст -> тоны (FEC + перемежитель + Gray + преамбула)
// ----------------------------------------------------------------------------
static uint8_t  s_mfsk16_out[MFSK16_MAX_MSG * 24];   // статический — не на стеке

static uint16_t mfsk16_encode(const char* msg, uint8_t* tones, uint16_t buf_size) {
  (void)tones; (void)buf_size;
  s_total = 0;
  fec_reset();
  s_msg_cp[0] = 0;
  s_cur_ci = 0;

  uint16_t n = 0;
  uint8_t* out = s_mfsk16_out;

  // Преамбула: 107 нулевых бит (clearbits) + preamble/3 нулевых бит (в эфир)
  for (int i = 0; i < MFSK16_PREAMBLE; i++) {
    uint8_t data = mfsk16_encode_bit(0);
    for (int k = 0; k < 2; k++) {
      fec_bitshreg = (fec_bitshreg << 1) | ((data >> k) & 1u);
      fec_bitstate++;
      if (fec_bitstate == MFSK16_IL_SIZE) {
        il_bits(&fec_bitshreg);
        fec_bitstate = 0;
        fec_bitshreg = 0;
      }
    }
  }
  for (int i = 0; i < MFSK16_PREAMBLE / 3; i++) {
    if (!fec_send_bit(0, out, &n)) return 0;
  }

  // START: CR STX CR
  if (!fec_send_code(mfsk_varicode['\r'], out, &n)) return 0;
  if (!fec_send_code(mfsk_varicode[2],   out, &n)) return 0;   // STX
  if (!fec_send_code(mfsk_varicode['\r'], out, &n)) return 0;

  // Полезная нагрузка: для каждого символа — varicode
  uint8_t cp_cnt = 1;
  for (const char* p = msg; *p; ) {
    uint8_t b1 = (uint8_t)*p++;
    uint16_t ucp = b1;
    if ((b1 == 0xD0 || b1 == 0xD1) && *p) {
      uint8_t b2 = (uint8_t)*p++;
      ucp = ((uint16_t)(b1 & 0x1F) << 6) | (b2 & 0x3F);
      if (cp_cnt <= MFSK16_MAX_MSG) {
        s_msg_cp[cp_cnt] = ucp;
        s_cur_ci = cp_cnt++;
      }
      if (!fec_send_code(mfsk_varicode[b1], out, &n)) return 0;
      if (!fec_send_code(mfsk_varicode[b2], out, &n)) return 0;
    } else {
      if (cp_cnt <= MFSK16_MAX_MSG) {
        s_msg_cp[cp_cnt] = ucp;
        s_cur_ci = cp_cnt++;
      }
      if (!fec_send_code(mfsk_varicode[b1], out, &n)) return 0;
    }
  }
  s_cur_ci = 0;

  // FLUSH: CR EOT CR + 1 + preamble нулей
  if (!fec_send_code(mfsk_varicode['\r'], out, &n)) return 0;
  if (!fec_send_code(mfsk_varicode[4],   out, &n)) return 0;   // EOT
  if (!fec_send_code(mfsk_varicode['\r'], out, &n)) return 0;
  if (!fec_send_bit(1, out, &n)) return 0;
  for (int i = 0; i < MFSK16_PREAMBLE; i++) {
    if (!fec_send_bit(0, out, &n)) return 0;
  }

  // Gray-маппинг и упаковка в s_tones
  for (uint16_t i = 0; i < n; i++) {
    uint8_t tone = mfsk16_grayencode(out[i] & (MFSK16_NUMTONES - 1));
    if (s_total >= MFSK16_MAX_MSG * 24) return 0;
    s_tones[s_total++] = tone;
  }
  return s_total;
}

// ----------------------------------------------------------------------------
// Сервис: выдать тон по абсолютному расписанию
// ----------------------------------------------------------------------------
static bool mfsk16_service(void) {
  if (s_finished) return true;
  uint64_t now = time_us_64();
  uint64_t t_slot = s_t0 + (uint64_t)s_pos * MFSK16_SYMBOL_US;
  if (now < t_slot) return true;

  if (s_pos >= s_total) {
    s_finished = true;
    vfo_key(false);
    led_tx(false);
    if (Serial) Serial.println('"');
    disp_putc('\n');
    return true;
  }

  if (!vfo_tone(s_tones[s_pos])) {
    diag_event(EV_TX_ABORT, TX_STOP_VFO_ERROR);
    led_tx(false);
    return false;
  }
  uint8_t ci = s_tone_ci[s_pos];
  uint16_t cp = (ci != s_printed_ci) ? s_msg_cp[ci] : 0;
  s_printed_ci = ci;
  gui_status_set_char(cp, s_pos, s_total);
  led_tx(true);
  s_pos++;
  if (s_pos >= s_total) {
    s_finished = true;
    vfo_key(false);
    led_tx(false);
    if (Serial) Serial.println('"');
    disp_putc('\n');
  }
  return true;
}

static void mfsk16_start(uint64_t t0_us) {
  s_t0 = t0_us;
  s_pos = 0;
  s_printed_ci = 0;
  s_finished = (s_total == 0);
  if (!s_finished) gui_status_set_char(0, 0, s_total);
  vfo_key(true);
  led_tx(true);
  disp_putc('>');
}

static void mfsk16_abort(void) {
  s_finished = true;
  vfo_key(false);
  led_tx(false);
  if (Serial) Serial.println(F("\" (abort)"));
  disp_putc('\n');
}

static bool mfsk16_is_finished(void) { return s_finished; }

bool mfsk16_load_message(const char* msg) {
  if (!msg || !*msg) return false;
  return mfsk16_encode(msg, nullptr, 0) > 0;
}

static const Mode s_mfsk16 = {
  .desc        = mfsk16_desc,
  .encode      = mfsk16_encode,
  .start       = mfsk16_start,
  .service     = mfsk16_service,
  .abort       = mfsk16_abort,
  .is_finished = mfsk16_is_finished,
};

const Mode* mode_mfsk16(void) { return &s_mfsk16; }

