// ============================================================================  
// src/modes/rsid.cpp — RSID-маркер: 16 тонов, шаг 11025/512 Гц, 15 символов по 512/11025 с  
// Код мода → 2 символа данных + 13 паритетных (RS over GF(16)).  
// Частота задачи = базовая; тоны 0..15 вверх от base_offset.  
// ============================================================================  
  
#include "mode_iface.h"  
#include "rsid.h"  
#include "../vfo/vfo_iface.h"  
#include "../vfo/vfo.h"  
#include "../diagnostics.h"  
#include "../beacon_state.h"  
  
extern void vfo_si5351_set_deadline(uint64_t t_boundary_us);  
  
#define RSID_NTONES     16
#define RSID_STEP_MILLIHZ 10766ULL  // 11025/1024 = 10.766 Гц (fldigi)
#define RSID_SYMBOL_US  92880UL     // 1024/11025 с ≈ 92.88 мс
#define RSID_NSYMS      15
  
// ----------------------------------------------------------------------------  
#define RSID_ESCAPE_CODE  6     // ESCAPE-бёрст для второго набора (коды > 255)
#define RSID_MAX_SYMS     (2 * RSID_NSYMS)   // 30 — до двух бёрстов

static uint8_t  s_tones[RSID_MAX_SYMS];  
static uint16_t s_total;  
static uint16_t s_pos;  
static uint64_t s_t0;  
static bool     s_finished;  
  
// ----------------------------------------------------------------------------    
// Кодирование по fldigi rsid.cxx Encode(): RS(15,3) над GF(16).  
// rsid[0]=code>>8, rsid[1]=(code>>4)&0xF, rsid[2]=code&0xF, далее 12 раундов  
// сдвига с XOR по таблице квадратов Squares[16][16] и indices[12].  
// ----------------------------------------------------------------------------    

// fldigi rsid.cxx / RP2040_beacon thor_modem.cpp — умножение в GF(16),  
// flat 256 = 16 строк × 16, доступ (row << 4) + col:  
static const uint8_t RSID_SQUARES[256] = {  
  0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0,  
  0, 1, 2, 3, 4, 5, 6, 7, 8, 9,10,11,12,13,14,15,  
  0, 2, 4, 6, 8,10,12,14, 9,11,13,15, 1, 3, 5, 7,  
  0, 3, 6, 5,12,15,10, 9, 1, 2, 7, 4,13,14,11, 8,  
  0, 4, 8,12, 9,13, 1, 5,11,15, 3, 7, 2, 6,10,14,  
  0, 5,10,15,13, 8, 7, 2, 3, 6, 9,12,14,11, 4, 1,  
  0, 6,12,10, 1, 7,13,11, 2, 4,14, 8, 3, 5,15, 9,  
  0, 7,14, 9, 5, 2,11,12,10,13, 4, 3,15, 8, 1, 6,  
  0, 8, 9, 1,11, 3, 2,10,15, 7, 6,14, 4,12,13, 5,  
  0, 9,11, 2,15, 6, 4,13, 7,14,12, 5, 8, 1, 3,10,  
  0,10,13, 7, 3, 9,14, 4, 6,12,11, 1, 5,15, 8, 2,  
  0,11,15, 4, 7,12, 8, 3,14, 5, 1,10, 9, 2, 6,13,  
  0,12, 1,13, 2,14, 3,15, 4, 8, 5, 9, 6,10, 7,11,  
  0,13, 3,14, 6,11, 5, 8,12, 1,15, 2,10, 7, 9, 4,  
  0,14, 5,11,10, 4,15, 1,13, 3, 8, 6, 7, 9, 2,12,  
  0,15, 7, 8,14, 1, 9, 6, 5,10, 2,13,11, 4,12, 3  
};
  
static const uint8_t RSID_INDICES[12] = {2,4,8,9,11,15,7,14,5,10,13,3};  
  
static uint16_t rsid_encode(uint16_t code, uint8_t* tones, uint16_t buf_size) {  
  if (buf_size < RSID_NSYMS) return 0;  
  
  uint8_t rsid[RSID_NSYMS] = {0};  
  rsid[0] = (uint8_t)(code >> 8);  
  rsid[1] = (uint8_t)((code >> 4) & 0x0F);  
  rsid[2] = (uint8_t)(code & 0x0F);  
  
  for (int i = 0; i < 12; i++) {  
    for (int j = RSID_NSYMS - 1; j > 0; j--)  
      rsid[j] = rsid[j - 1] ^ RSID_SQUARES[(rsid[j] << 4) + RSID_INDICES[i]];  
    rsid[0] = RSID_SQUARES[(rsid[0] << 4) + RSID_INDICES[i]];  
  }  
  
  memcpy(tones, rsid, RSID_NSYMS);  
  return RSID_NSYMS;  
}  
  
// ----------------------------------------------------------------------------  
static const ModeDesc s_desc = {  
  .id              = MODE_RSID,  
  .ntones          = RSID_NTONES,  
  .step_mHz        = RSID_STEP_MILLIHZ,    
  .symbol_us       = RSID_SYMBOL_US,    
  .narrowband      = true,    
  .max_msg_len     = 0,    
  .base_offset_mHz = -75366,   // -7×10766: тон 7 = центр на частоте задачи
};  
  
static const ModeDesc* rsid_desc(void) { return &s_desc; }  
  
static void rsid_start(uint64_t t0_us) {  
  s_t0 = t0_us; s_pos = 0; s_finished = (s_total == 0);  
}  
  
static bool rsid_service(void) {  
  if (s_finished) return true;  
  uint64_t now = time_us_64();  
  
  while (s_pos < s_total) {  
    uint64_t t_slot = s_t0 + (uint64_t)s_pos * RSID_SYMBOL_US;  
    if (now < t_slot + RSID_SYMBOL_US / 2) break;  
    s_pos++;  
  }  
  if (s_pos >= s_total) { s_finished = true; return true; }  
  
  uint64_t t_slot = s_t0 + (uint64_t)s_pos * RSID_SYMBOL_US;  
  if (now < t_slot) return true;  
  
  if (vfo_active_backend() == VFO_BACKEND_SI5351)  
    vfo_si5351_set_deadline(t_slot + RSID_SYMBOL_US);  
  
  if (!vfo_tone(s_tones[s_pos])) {  
    diag_event(EV_TX_ABORT, TX_STOP_VFO_ERROR);  
    return false;  
  }  
  s_pos++;  
  if (s_pos >= s_total) s_finished = true;  
  return true;  
}  
  
static void rsid_abort(void) { s_finished = true; }  
static bool rsid_is_finished(void) { return s_finished; }  
  
bool rsid_load_code(uint16_t code) {
  if (code > 0x0FFF) {               // RSID-код — 12 бит (3 ниббла)
    Serial.printf("[RSID] code=%u вне диапазона (max 4095)\n", (unsigned)code);
    return false;
  }
  s_total = 0;
  if (code > 255) {
    // Второй набор RSID (fldigi RSID_LIST2): ESCAPE-бёрст, потом код
    uint16_t n1 = rsid_encode(RSID_ESCAPE_CODE, s_tones, sizeof(s_tones));
    if (n1 == 0) return false;
    uint16_t n2 = rsid_encode(code, s_tones + n1, sizeof(s_tones) - n1);
    if (n2 == 0) return false;
    s_total = n1 + n2;
    Serial.printf("[RSID] ESCAPE=%u + code=%u tones=%u:", (unsigned)RSID_ESCAPE_CODE,
                  (unsigned)code, (unsigned)s_total);
  } else {
    s_total = rsid_encode(code, s_tones, sizeof(s_tones));
    Serial.printf("[RSID] code=%u tones=%u:", (unsigned)code, (unsigned)s_total);
  }
  for (uint16_t i = 0; i < s_total; i++)
    Serial.printf(" %u", (unsigned)s_tones[i]);
  Serial.println();
  return s_total > 0;
}
  
static const Mode s_rsid = {  
  .desc = rsid_desc, .encode = nullptr, .start = rsid_start,  
  .service = rsid_service, .abort = rsid_abort, .is_finished = rsid_is_finished,  
};  
  
const Mode* mode_rsid(void) { return &s_rsid; }
