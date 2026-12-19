// ============================================================================  
// src/modes/whell.cpp — мода WHELL (waterfall text), контракт Mode  
// Текст рисуется прямо на водопаде: каждая из 14 строк глифа 7x14 —  
// свой тон сетки (строка = частота, столбец = время).  
// «Чёрный» пиксель = тон строки на WHELL_PIXEL_MS, «белый» = тишина.  
// Шрифт — копия таблицы Feld Hell из hell.cpp (моды самостоятельны,  
// перекрёстных зависимостей нет; при правке шрифта править ОБЕ копии).  
// ============================================================================  
  
#include "mode_iface.h"  
#include "whell.h"  
#include "../vfo/vfo_iface.h"  
#include "../vfo/vfo.h"  
#include "../diagnostics.h"  
#include "../beacon_state.h"  
#include "../disp/disp.h"  
#include "../led.h"  
  
// ----------------------------------------------------------------------------  
// Параметры мода  
// ----------------------------------------------------------------------------  
#define WHELL_ROWS        14     // строк глифа = тонов сетки  
#define WHELL_COLS         7     // столбцов глифа  
#define WHELL_STEP_HZ    120     // шаг между строками, Гц (полоса глифа ~1.6 кГц;    
                                 // подбирается под масштаб водопада)    
#define WHELL_PIXEL_MS   100     // длительность пикселя, мс (столбец = 1.4 с,    
                                 // глиф ~11 с; 300 мс даёт сильный наклон)    
#define WHELL_MAX_MSG     64     // 64 симв ≈ 35 мин непрерывной передачи  
#define WHELL_PIX_GLYPH  (WHELL_ROWS * WHELL_COLS)   // 98 пикселей на глиф  
#define WHELL_GAP_PIX    WHELL_ROWS                  // пустой столбец между глифами  
#define WHELL_LEAD_PIX   WHELL_ROWS                  // стартовая пауза ~4 с    
#define WHELL_TAIL_PIX   WHELL_ROWS                  // хвост ~4 с    
#define WHELL_MAX_PIXELS (WHELL_MAX_MSG * (WHELL_PIX_GLYPH + WHELL_GAP_PIX) \
                          + WHELL_LEAD_PIX + WHELL_TAIL_PIX)  
  
// ----------------------------------------------------------------------------  
// Шрифт 7x14 — КОПИЯ таблицы из hell.cpp.  
// Глиф = 7 столбцов по 14 бит, бит 0 = нижний пиксель.  
// ----------------------------------------------------------------------------  
struct whell_glyph_t { char ch; uint16_t col[WHELL_COLS]; };  
  
static const whell_glyph_t WHELL_FONT[] = {  
  {' ', {0x00,0x00,0x00,0x00,0x00,0x00,0x00}},  
  {'A', {0x1F80,0x24C0,0x4440,0x4440,0x24C0,0x1F80,0x0000}},  
  {'B', {0x7FC0,0x4920,0x4920,0x4920,0x4920,0x36C0,0x0000}},  
  {'C', {0x3F80,0x4040,0x4040,0x4040,0x4040,0x2080,0x0000}},  
  {'D', {0x7FC0,0x4040,0x4040,0x4040,0x4040,0x3F80,0x0000}},  
  {'E', {0x7FC0,0x4940,0x4940,0x4940,0x4940,0x4040,0x0000}},  
  {'F', {0x7FC0,0x4840,0x4840,0x4840,0x4840,0x4040,0x0000}},  
  {'G', {0x3F80,0x4040,0x4040,0x4440,0x4440,0x27C0,0x0000}},  
  {'H', {0x7FC0,0x0800,0x0800,0x0800,0x0800,0x7FC0,0x0000}},  
  {'I', {0x4040,0x4040,0x7FC0,0x4040,0x4040,0x0000,0x0000}},  
  {'J', {0x0040,0x4040,0x4040,0x4040,0x7F80,0x0000,0x0000}},  
  {'K', {0x7FC0,0x0800,0x1C00,0x3600,0x6300,0x4140,0x0000}},  
  {'L', {0x7FC0,0x0040,0x0040,0x0040,0x0040,0x0040,0x0000}},  
  {'M', {0x7FC0,0x3000,0x0C00,0x0C00,0x3000,0x7FC0,0x0000}},  
  {'N', {0x7FC0,0x3000,0x0C00,0x0300,0x00C0,0x7FC0,0x0000}},  
  {'O', {0x3F80,0x4040,0x4040,0x4040,0x4040,0x3F80,0x0000}},  
  {'P', {0x7FC0,0x4840,0x4840,0x4840,0x4840,0x7800,0x0000}},  
  {'Q', {0x3F80,0x4040,0x4440,0x4240,0x4140,0x3FC0,0x0000}},  
  {'R', {0x7FC0,0x4840,0x4C40,0x4A40,0x4940,0x78C0,0x0000}},  
  {'S', {0x3880,0x4440,0x4240,0x4140,0x40C0,0x38C0,0x0000}},  
  {'T', {0x4000,0x4000,0x7FC0,0x4000,0x4000,0x0000,0x0000}},  
  {'U', {0x7F80,0x0040,0x0040,0x0040,0x0040,0x7F80,0x0000}},  
  {'V', {0x7F00,0x0080,0x0040,0x0040,0x0080,0x7F00,0x0000}},  
  {'W', {0x7F80,0x0040,0x0070,0x0070,0x0040,0x7F80,0x0000}},  
  {'X', {0x6180,0x1600,0x0800,0x0800,0x1600,0x6180,0x0000}},  
  {'Y', {0x7000,0x0C00,0x03C0,0x0C00,0x7000,0x0000,0x0000}},  
  {'Z', {0x40C0,0x4140,0x4240,0x4440,0x4840,0x7040,0x0000}},  
  {'0', {0x3F80,0x40C0,0x4140,0x4240,0x4440,0x3F80,0x0000}},  
  {'1', {0x0000,0x4040,0x4040,0x7FC0,0x0040,0x0040,0x0000}},  
  {'2', {0x60C0,0x5040,0x4840,0x4440,0x4440,0x7840,0x0000}},  
  {'3', {0x4080,0x4440,0x4440,0x4440,0x4440,0x3B80,0x0000}},  
  {'4', {0x0C00,0x1400,0x2400,0x4400,0x7FC0,0x0400,0x0000}},  
  {'5', {0x7880,0x4440,0x4440,0x4440,0x4440,0x3B80,0x0000}},  
  {'6', {0x3F80,0x4440,0x4440,0x4440,0x4440,0x0380,0x0000}},  
  {'7', {0x4000,0x4000,0x43C0,0x4400,0x4800,0x7000,0x0000}},  
  {'8', {0x3B80,0x4440,0x4440,0x4440,0x4440,0x3B80,0x0000}},  
  {'9', {0x3800,0x4440,0x4440,0x4440,0x4440,0x3F80,0x0000}},  
  {'.', {0x0000,0x0040,0x0040,0x0000,0x0000,0x0000,0x0000}},  
  {',', {0x0000,0x0060,0x0040,0x0000,0x0000,0x0000,0x0000}},  
  {'?', {0x3000,0x4000,0x40C0,0x4180,0x4600,0x3800,0x0000}},  
  {'/', {0x00C0,0x0300,0x0C00,0x3000,0x4000,0x0000,0x0000}},  
  {'-', {0x0800,0x0800,0x0800,0x0800,0x0800,0x0800,0x0000}},  
  {'+', {0x0800,0x0800,0x3E00,0x0800,0x0800,0x0000,0x0000}},  
  {'=', {0x1400,0x1400,0x1400,0x1400,0x1400,0x1400,0x0000}},  
  {'!', {0x0000,0x0000,0x7D80,0x0000,0x0000,0x0000,0x0000}},  
  {':', {0x0000,0x0000,0x0880,0x0000,0x0000,0x0000,0x0000}},  
  {'\'',{0x0000,0x0000,0x7000,0x0000,0x0000,0x0000,0x0000}},  
  {'"', {0x0000,0x6000,0x0000,0x6000,0x0000,0x0000,0x0000}},  
  {'(', {0x0000,0x1F00,0x2080,0x4040,0x0000,0x0000,0x0000}},  
  {')', {0x0000,0x4040,0x2080,0x1F00,0x0000,0x0000,0x0000}},  
};  
#define WHELL_FONT_N  (sizeof(WHELL_FONT) / sizeof(WHELL_FONT[0]))  
  
static const whell_glyph_t* whell_lookup(char ch) {  
    if (ch >= 'a' && ch <= 'z') ch -= 32;      // верхний регистр  
    for (uint8_t i = 0; i < WHELL_FONT_N; i++)  
        if (WHELL_FONT[i].ch == ch) return &WHELL_FONT[i];  
    return nullptr;  
}  

// ----------------------------------------------------------------------------  
// Буфер пикселей: 0 = тишина, 1..14 = тон строки (тон = значение - 1)  
// ----------------------------------------------------------------------------  
static uint8_t  s_pixels[WHELL_MAX_PIXELS];  
static uint16_t s_total;  
static uint64_t s_t0;  
static bool     s_key_state;  
static uint8_t  s_cur_tone;          // текущий выданный тон (0xFF = тишина)  
static bool     s_finished;  
static char     s_msg[WHELL_MAX_MSG + 1];  
static int16_t  s_printed_chr;  
  
// ----------------------------------------------------------------------------  
// ModeDesc  
// ----------------------------------------------------------------------------  
static const ModeDesc s_whell_desc = {  
  MODE_WHELL,  
  WHELL_ROWS,                          // ntones = 14 — строка = тон  
  (uint64_t)WHELL_STEP_HZ * 1000ULL,   // step_mHz = 200 Гц  
  (uint32_t)WHELL_PIXEL_MS * 1000UL,   // symbol_us = пиксель  
  false,                               // narrowband  
  WHELL_MAX_MSG,  
  0                                    // base_offset_mHz  
};  
static const ModeDesc* whell_desc(void) { return &s_whell_desc; }  
  
// ----------------------------------------------------------------------------    
// encode: сканирование ПО СТОЛБЦАМ (col = ось времени = горизонталь глифа).    
// Внутри столбца — row 0..13 сверху вниз; row 0 = верх глифа = тон 13 =    
// верх полосы. Чёрный пиксель → тон+1, белый → 0 (тишина).    
// ----------------------------------------------------------------------------    
static uint16_t whell_encode(const char* msg, uint8_t* tones, uint16_t buf_size) {  
    uint32_t n = 0;  
    for (uint32_t i = 0; i < WHELL_LEAD_PIX && n < buf_size; i++) tones[n++] = 0;  
  
    for (const char* p = msg; *p; p++) {  
        const whell_glyph_t* g = whell_lookup(*p);  
        if (!g) continue;                       // неизвестные/UTF-8 — пропуск  
        // Сканирование ПО СТОЛБЦАМ: col = ось времени, row = частота.    
        // Белые пиксели НЕ занимают эфир — столбец = только его чёрные    
        // точки подряд (2-5 слотов вместо 14) → штрихи плотные по времени.    
        // row 0 = верх глифа = тон 13 = верх полосы.    
        for (uint8_t col = 0; col < WHELL_COLS; col++) {    
            for (uint8_t row = 0; row < WHELL_ROWS; row++) {    
                bool black = (g->col[col] >> (WHELL_ROWS - 1 - row)) & 1;    
                if (black) tones[n++] = (uint8_t)(WHELL_ROWS - row);    
            }    
        }    
        for (uint8_t i = 0; i < WHELL_GAP_PIX; i++) tones[n++] = 0;    
    }  
  
    for (uint32_t i = 0; i < WHELL_TAIL_PIX && n < buf_size; i++) tones[n++] = 0;  
    return (n > WHELL_LEAD_PIX) ? (uint16_t)n : 0;  
}  
  
// ----------------------------------------------------------------------------  
static void whell_start(uint64_t t0_us) {  
    s_t0          = t0_us;  
    // Ключ УЖЕ поднят вызывающим (st_tx_prepare / seg_advance) — стартуем  
    // с true, иначе первая пауза не опустит несущую (баг HELL).  
    s_key_state   = true;  
    s_cur_tone    = 0xFF;  
    s_finished    = false;  
    s_printed_chr = -1;  
}  
  
static bool whell_service(void) {  
    if (s_finished) return true;  
  
    uint64_t now = time_us_64();  
    if (now < s_t0) return true;  
  
    uint32_t pos = (uint32_t)((now - s_t0) / ((uint64_t)WHELL_PIXEL_MS * 1000ULL));  
  
    if (pos >= s_total) {  
        s_finished = true;  
        vfo_key(false);  
        s_key_state = false;  
        led_tx(false);  
        if (Serial) Serial.println('"');  
        disp_putc('\n');  
        return true;  
    }  
  
    // Эхо: при входе в глиф печатаем его символ  
    if (pos >= WHELL_LEAD_PIX) {  
        uint32_t rel   = pos - WHELL_LEAD_PIX;  
        uint32_t glyph = rel / (WHELL_PIX_GLYPH + WHELL_GAP_PIX);  
        uint32_t off   = rel % (WHELL_PIX_GLYPH + WHELL_GAP_PIX);  
        if (off < WHELL_PIX_GLYPH && (int16_t)glyph != s_printed_chr) {  
            uint32_t k = 0;  
            for (uint16_t i = 0; s_msg[i]; i++) {  
                if (!whell_lookup(s_msg[i])) continue;  
                if (k == glyph) {  
                    if (s_printed_chr < 0 && Serial) Serial.print(F("[WHELL] \""));  
                    s_printed_chr = (int16_t)glyph;  
                    if (Serial) Serial.write(s_msg[i]);  
                    disp_putc(s_msg[i]);  
                    break;  
                }  
                k++;  
            }  
        }  
    }  
  
    uint8_t px = s_pixels[pos];  
    if (px == 0) {                              // белый пиксель — тишина  
        if (s_key_state) {  
            if (!vfo_key(false)) {  
                diag_event(EV_TX_ABORT, TX_STOP_VFO_ERROR);  
                return false;  
            }  
            s_key_state = false;  
            s_cur_tone  = 0xFF;  
            led_tx(false);  
        }  
    } else {                                    // чёрный — тон строки px-1    
        uint8_t tone = (uint8_t)(px - 1);    
        // Порядок строго key→tone: vfo_tone() при опущенном ключе    
        // возвращает false (vfo.cpp: s_keyed==false → ошибка → TX_ABORT).    
        if (!s_key_state) {    
            if (!vfo_key(true)) {    
                diag_event(EV_TX_ABORT, TX_STOP_VFO_ERROR);    
                return false;    
            }    
            s_key_state = true;    
            led_tx(true);    
            s_cur_tone  = 0xFF;                 // после подъёма ключа тон перевыдать    
        }    
        if (tone != s_cur_tone) {    
            if (!vfo_tone(tone)) {    
                diag_event(EV_TX_ABORT, TX_STOP_VFO_ERROR);    
                return false;    
            }    
            s_cur_tone = tone;    
        }  
    }    
    return true;  
}  
  
static void whell_abort(void) {  
    s_finished = true;  
    vfo_key(false);  
    s_key_state = false;  
    led_tx(false);  
    if (Serial) Serial.println(F("\" (abort)"));  
    disp_putc('\n');  
}  
static bool whell_is_finished(void) { return s_finished; }  
  
// ----------------------------------------------------------------------------  
bool whell_load_message(const char* msg) {  
    if (!msg || !*msg) return false;  
    if (strlen(msg) > WHELL_MAX_MSG) return false;  
    strncpy(s_msg, msg, WHELL_MAX_MSG);  
    s_msg[WHELL_MAX_MSG] = 0;  
    s_total = whell_encode(msg, s_pixels, sizeof(s_pixels));  
    return s_total > 0;  
}  
  
// ----------------------------------------------------------------------------  
static const Mode s_whell = {  
  .desc        = whell_desc,  
  .encode      = whell_encode,  
  .start       = whell_start,  
  .service     = whell_service,  
  .abort       = whell_abort,  
  .is_finished = whell_is_finished,  
};  
  
const Mode* mode_whell(void) { return &s_whell; }

