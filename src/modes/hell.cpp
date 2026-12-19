// ============================================================================  
// src/modes/hell.cpp — мода Feld Hell (Hellschreiber), контракт Mode  
// Растровая передача текста: каждый символ — матрица 7 столбцов x 14 строк.  
// Сканирование: слева направо по столбцам, внутри столбца — снизу вверх.  
// Пиксель = 8163 мкс (122.5 бод), чёрный пиксель = несущая (vfo_key(1)).  
// Шрифт — классическая таблица Feld Hell (как в fldigi hell.cxx):  
// глиф = 7 байт, байт = столбец, бит 0 = нижний пиксель.  
// ============================================================================  
  
#include "mode_iface.h"  
#include "hell.h"  
#include "../vfo/vfo_iface.h"  
#include "../vfo/vfo.h"  
#include "../diagnostics.h"  
#include "../beacon_state.h"  
#include "../disp/disp.h"          // disp_putc — эхо на дисплей  
#include "../led.h"                // led_tx — TX-индикатор на [PIN_LED]  
  
// ----------------------------------------------------------------------------  
// Параметры мода  
// ----------------------------------------------------------------------------  
#define HELL_NTONES     1  
#define HELL_MAX_MSG    256  
#define HELL_COLS       7          // столбцов в глифе  
#define HELL_ROWS       14         // пикселей в столбце  
#define HELL_PIX_GLYPH  (HELL_COLS * HELL_ROWS)          // 98  
#define HELL_GAP_PIX    HELL_ROWS  // межсимвольный зазор: 1 пустой столбец  
#define HELL_LEAD_PIX   (2 * HELL_PIX_GLYPH)  // стартовая тишина ~2 глифа  
#define HELL_TAIL_PIX   HELL_PIX_GLYPH        // хвост ~1 глиф  
#define HELL_MAX_PIXELS (HELL_MAX_MSG * (HELL_PIX_GLYPH + HELL_GAP_PIX) + \
                         HELL_LEAD_PIX + HELL_TAIL_PIX)  
#define HELL_PIXEL_US   8163       // 122.5 бод  
  
// ----------------------------------------------------------------------------  
// Шрифт Feld Hell: 7 байт на глиф, байт = столбец (бит 0 = низ).  
// Таблица по fldigi hell.cxx (символы ' '..'Z', 0-9 и знаки).  
// ----------------------------------------------------------------------------  
struct hell_glyph_t { char ch; uint16_t col[HELL_COLS]; };  // столбец = 14 бит (бит 0 = низ)
static const hell_glyph_t HELL_FONT[] = {  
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
#define HELL_FONT_LEN (sizeof(HELL_FONT)/sizeof(HELL_FONT[0]))  
  
static const hell_glyph_t* hell_lookup(char c) {  
    if (c >= 'a' && c <= 'z') c -= 32;  
    for (uint8_t i = 0; i < HELL_FONT_LEN; i++)  
        if (HELL_FONT[i].ch == c) return &HELL_FONT[i];  
    return nullptr;  
}  
  
// ----------------------------------------------------------------------------  
// Состояние сеанса  
// ----------------------------------------------------------------------------  
static uint8_t  s_pixels[HELL_MAX_PIXELS]; // 1 = излучаем, 0 = тишина  
static uint16_t s_total;  
static uint16_t s_pos;  
static uint64_t s_t0;                      // время старта посылки  
static bool     s_key_state;               // текущее состояние ключа  
static bool     s_finished;  
static char     s_msg[HELL_MAX_MSG + 1];   // копия текста для эхо-вывода  
static int16_t  s_printed_chr;             // последний напечатанный символ  
  
// ----------------------------------------------------------------------------  
static const ModeDesc s_desc = {  
  .id              = MODE_HELL,  
  .ntones          = HELL_NTONES,  
  .step_mHz        = 0,                  // один тон, сетки нет  
  .symbol_us       = HELL_PIXEL_US,      // пиксель = 8163 мкс (122.5 бод)  
  .narrowband      = false,  
  .max_msg_len     = HELL_MAX_MSG,  
  .base_offset_mHz = 0,                  // несущая ровно на freq_hz задачи  
};  
  
static const ModeDesc* hell_desc(void) { return &s_desc; }  
  
// ----------------------------------------------------------------------------  
// Кодирование: текст -> растровая последовательность пикселей.  
// tones[] получает состояние ключа (0/1) — service() подаёт его в vfo_key().  
// ----------------------------------------------------------------------------  
static uint16_t hell_encode(const char* msg, uint8_t* tones, uint16_t buf_size) {  
    uint16_t n = 0;  
  
    auto push = [&](uint8_t px) -> bool {  
        if (n >= buf_size) return false;  
        tones[n++] = px;  
        return true;  
    };  
    auto push_gap = [&](uint16_t cnt) -> bool {  
        while (cnt--) if (!push(0)) return false;  
        return true;  
    };  
  
    // Стартовая тишина — приёмник захватывает кадр до первого глифа  
    if (!push_gap(HELL_LEAD_PIX)) return 0;  
  
    for (const char* p = msg; *p; p++) {  
        const hell_glyph_t* g = hell_lookup(*p);  
        if (!g) continue;                       // неизвестный символ — пропуск  
        for (uint8_t col = 0; col < HELL_COLS; col++) {  
            for (int8_t row = HELL_ROWS - 1; row >= 0; row--) {  
                // бит 0 = нижний пиксель → сканируем снизу вверх  
                if (!push((g->col[col] >> row) & 1)) return 0;  
            }  
        }  
        if (!push_gap(HELL_GAP_PIX)) return 0;  // межсимвольный зазор  
    }  
  
    if (!push_gap(HELL_TAIL_PIX)) return 0;     // хвост: чистое завершение  
    return n;  
}  
  
// ----------------------------------------------------------------------------  
static void hell_start(uint64_t t0_us) {  
    s_t0          = t0_us;  
    s_pos         = 0;  
    // Ключ УЖЕ поднят вызывающим (st_tx_prepare / seg_advance делают  
    // vfo_key(true) до start()) — трекер обязан стартовать с true,  
    // иначе первая пауза никогда не опустит несущую.  
    s_key_state   = true;
    s_finished    = (s_total == 0);  
    s_printed_chr = -1;  
    disp_putc('>');                      // префикс передачи в скролл-буфере  
}  
  
// ----------------------------------------------------------------------------  
// Сервис: слоты фиксированной длины (пиксель = 8163 мкс).  
// Позиция вычисляется напрямую: pos = (now - t0) / pixel_us —  
// нет накопления ошибки, просроченные пиксели перескакиваются.  
// ----------------------------------------------------------------------------  
static bool hell_service(void) {  
    if (s_finished) return true;  
  
    uint64_t now = time_us_64();  
    if (now < s_t0) return true;  
  
    uint32_t pos = (uint32_t)((now - s_t0) / HELL_PIXEL_US);  
    if (pos >= s_total) {  
        s_finished = true;  
        if (s_key_state) { vfo_key(false); s_key_state = false; }  
        led_tx(false);  
        if (Serial) Serial.println('"'); // закрыть эхо-строку  
        disp_putc('\n');  
        return true;  
    }  
  
    // Эхо: при переходе к новому глифу печатаем его символ.  
    // Глиф i занимает пиксели [LEAD + i*(98+GAP) .. +98).  
    if (pos >= HELL_LEAD_PIX) {  
        uint32_t rel   = pos - HELL_LEAD_PIX;  
        uint32_t glyph = rel / (HELL_PIX_GLYPH + HELL_GAP_PIX);  
        uint32_t off   = rel % (HELL_PIX_GLYPH + HELL_GAP_PIX);  
        if (off < HELL_PIX_GLYPH && (int16_t)glyph != s_printed_chr) {  
            // найти glyph-й печатный символ в s_msg (пропущенные не считаем)  
            uint32_t k = 0;  
            for (uint16_t i = 0; s_msg[i]; i++) {  
                if (!hell_lookup(s_msg[i])) continue;  
                if (k == glyph) {  
                    if (s_printed_chr < 0 && Serial) Serial.print(F("[HELL] \""));  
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
    if (px != s_key_state) {             // ключ дёргаем только при смене  
        if (!vfo_key(px)) {  
            diag_event(EV_TX_ABORT, TX_STOP_VFO_ERROR);  
            return false;  
        }  
        s_key_state = px;  
        led_tx(px != 0);  
    }  
    s_pos = (uint16_t)pos;  
    return true;  
}  
  
static void hell_abort(void) {  
    s_finished = true;  
    vfo_key(false);                          // ключ в тишину при аварии  
    s_key_state = false;  
    led_tx(false);  
    if (Serial) Serial.println(F("\" (abort)"));  
    disp_putc('\n');  
}  
static bool hell_is_finished(void) { return s_finished; }  
  
// ----------------------------------------------------------------------------  
bool hell_load_message(const char* msg) {  
    if (!msg || !*msg) return false;  
    if (strlen(msg) > HELL_MAX_MSG) return false;  // fail, не truncate  
    strncpy(s_msg, msg, HELL_MAX_MSG);  
    s_msg[HELL_MAX_MSG] = 0;  
    s_total = hell_encode(msg, s_pixels, sizeof(s_pixels));  
    return s_total > 0;  
}  
  
// ----------------------------------------------------------------------------  
static const Mode s_hell = {  
  .desc        = hell_desc,  
  .encode      = hell_encode,  
  .start       = hell_start,  
  .service     = hell_service,  
  .abort       = hell_abort,  
  .is_finished = hell_is_finished,  
};  
  
const Mode* mode_hell(void) { return &s_hell; }

