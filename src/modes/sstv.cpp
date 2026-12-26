// ============================================================================
// src/modes/sstv.cpp — кодер SSTV (Robot 36/72, Martin M1/M2, Scottie S1/S2)
// ============================================================================

#include "mode_iface.h"
#include "sstv.h"
#include "../vfo/vfo_iface.h"
#include "../vfo/vfo.h"
#include "../diagnostics.h"
#include "../beacon_state.h"
#include "../disp/disp.h"
#include "../led.h"
#include "../ui/gui_status.h"
#include "../storage/flash_store.h"
#include "../vfo/si5351_driver.h"
#include "../watchdog.h"
#include "sstv_pics.h"
#include <string.h>
#include <ctype.h>

extern const uint8_t FONT5x7[95][5];

// Сетка 177 тонов (uint8_t!) с шагом 6.25 Гц от 1200 Гц (тон 0) до 2300 Гц (тон 176)
#define SSTV_NTONES       177
#define SSTV_STEP_MHZ     6250ULL
#define SSTV_BASE_OFF_MHZ (-700000LL) // тон 0 = freq - 700 Гц (1200 Гц Sync)
#define TONE_SYNC         0           // 1200 Гц
#define TONE_VIS0         16          // 1300 Гц
#define TONE_BLACK        48          // 1500 Гц (Porch / 0%)
#define TONE_WHITE        176         // 2300 Гц (100%, 128 градаций)

enum SstvSub : uint8_t {
  SSTV_R36   = 0,
  SSTV_R72   = 1,
  SSTV_PD120 = 2,
  SSTV_M1    = 3,
  SSTV_M2    = 4,
  SSTV_S1    = 5,
  SSTV_S2    = 6,
  SSTV_SDX   = 7,
  SSTV_PD50  = 8,
  SSTV_PD90  = 9,
  SSTV_SC180 = 10,
  SSTV_BW8   = 11,
  SSTV_BW12  = 12,
};

struct SstvSpec {
  uint8_t  vis;
  uint16_t height;
  uint32_t sync_us;
  uint32_t porch_us;
  uint32_t sep_us;
  uint32_t chan_us;    // длительность одного канала (320 пикселей)
  uint32_t chroma_us;  // для Robot: длительность канала цветности
};

static const SstvSpec kSpecs[13] = {
  { 8,  240,  9000, 3000, 4500,  88000, 44000 }, // Robot 36
  { 12, 240,  9000, 3000, 4500, 138000, 69000 }, // Robot 72
  { 95, 256, 20000, 2080,    0, 121600,     0 }, // PD 120 (пары строк, 126 с)
  { 44, 256,  4862,  572,  572, 146432,     0 }, // Martin M1
  { 40, 256,  4862,  572,  572,  73216,     0 }, // Martin M2
  { 60, 256,  9000, 1500, 1500, 138240,     0 }, // Scottie S1
  { 56, 256,  9000, 1500, 1500,  88064,     0 }, // Scottie S2
  { 76, 256,  9000, 1500, 1500, 345600,     0 }, // Scottie DX
  { 93, 256, 20000, 2080,    0,  91520,     0 }, // PD 50 (пары строк)
  { 99, 256, 20000, 2080,    0, 170240,     0 }, // PD 90 (пары строк)
  { 55, 256,  5522,  500,    0, 235000,     0 }, // Wraase SC2-180 (R -> G -> B)
  { 2,  120,  6000,  500,  500,  60000,     0 }, // Robot 8 B/W (ч/б: 60+0.5+6+0.5 = 67 мс/стр)
  { 6,  120,  6000, 1000, 1000,  92000,     0 }, // Robot 12 B/W (ч/б: 92+1+6+1 = 100 мс/стр)
};

static ModeDesc s_desc = {
  .id              = MODE_SSTV,
  .ntones          = SSTV_NTONES,
  .step_mHz        = SSTV_STEP_MHZ,
  .symbol_us       = 450,
  .narrowband      = false,
  .max_msg_len     = 64,
  .base_offset_mHz = SSTV_BASE_OFF_MHZ,
};

static const ModeDesc* sstv_desc(void) { return &s_desc; }

static SstvSub  s_sub        = SSTV_R36;
static bool     s_finished   = true;
static uint64_t s_t0         = 0;
static uint64_t s_elapsed_us = 0; // накопленное время внутри кадра (для точного тайминга без дрейфа)
static uint8_t  s_phase      = 0; // 0=VIS, 1=строки, 2=конец
static uint8_t  s_vis_step   = 0;
static uint16_t s_row        = 0;
static uint8_t  s_substep    = 0; // шаг внутри строки
static uint16_t s_pix        = 0;
static int16_t  s_last_tone  = -1;
static char     s_overlay[36];
static uint8_t  s_pic_id     = 0; // 0=авто (PIC.BMP или #1), 1=Вышка, 2=Спутник, 3=Яги

// Строчные буферы в общем g_mode_scratch (0 байт статической RAM)
#define s_line_rgb ((uint8_t*)(g_mode_scratch + 0))       // 320 * 3 = 960 Б (R,G,B)
#define s_line_next ((uint8_t*)(g_mode_scratch + 960))    // 960 Б (для усреднения Cr/Cb в R36)

void sstv_set_submode(uint32_t submode) {
  switch (submode) {
    case 8u:   s_sub = SSTV_BW8;   break;
    case 6u:   s_sub = SSTV_BW12;  break;
    case 72u:  s_sub = SSTV_R72;   break;
    case 120u: s_sub = SSTV_PD120; break;
    case 1u:   s_sub = SSTV_M1;    break;
    case 2u:   s_sub = SSTV_M2;    break;
    case 11u:  s_sub = SSTV_S1;    break;
    case 12u:  s_sub = SSTV_S2;    break;
    case 76u:  s_sub = SSTV_SDX;   break;
    case 50u:  s_sub = SSTV_PD50;  break;
    case 90u:  s_sub = SSTV_PD90;  break;
    case 180u: s_sub = SSTV_SC180; break;
    default:   s_sub = SSTV_R36;   break;
  }
}

static inline uint16_t val_to_tone(uint8_t v) {
  return (uint16_t)(TONE_BLACK + (v >> 1));
}

static void set_tone_fast(uint16_t t) {
  if ((int16_t)t == s_last_tone) return;
  s_last_tone = (int16_t)t;
  vfo_tone(t);
}

// Загрузка строки y (0..height-1) в s_line_rgb (R,G,B) + наложение плашки телеметрии
static void sstv_render_row(uint16_t y, uint8_t* out_rgb) {
  uint16_t H = kSpecs[s_sub].height;
  // Для 120-строчных B/W берём каждую 2-ю строку; для 240-строчных — центральные 240 строк
  uint16_t src_y = (H == 120u) ? (uint16_t)(y * 2u + 8u)
                 : (H == 240u) ? (uint16_t)(y + 8u) : y;
  uint8_t slot = (s_pic_id >= 1u && s_pic_id <= FS_PIC_SLOTS) ? (uint8_t)(s_pic_id - 1u) : 0u;

  if (flash_pic_is_valid(slot)) {
    const uint8_t* p = flash_pic_xip_ptr(slot);
    uint32_t data_off = 54u;
    int32_t h_bmp = 256;
    memcpy(&data_off, p + 10, 4);
    memcpy(&h_bmp,    p + 22, 4);
    uint16_t bmp_row = (h_bmp > 0) ? (uint16_t)(255u - src_y) : src_y;
    const uint8_t* src = p + data_off + (uint32_t)bmp_row * 960u;
    for (uint16_t x = 0; x < 320u; x++) {
      out_rgb[x * 3 + 0] = src[x * 3 + 2]; // R
      out_rgb[x * 3 + 1] = src[x * 3 + 1]; // G
      out_rgb[x * 3 + 2] = src[x * 3 + 0]; // B
    }
  } else {
    // Если слот на диске не перезаписан пользователем — берём встроенную заставку (1..3)
    sstv_builtin_render_row((uint8_t)(slot + 1u), src_y, out_rgb);
  }

  // Наложение живой телеметрии внизу кадра (последние 20 строк, 2x шрифт 10x14)
  if (s_overlay[0] && y >= (uint16_t)(H - 20u)) {
    // Затемняем фон в 3 раза (полупрозрачная тёмная плашка)
    for (uint16_t i = 0; i < 320u * 3u; i++) out_rgb[i] = (uint8_t)(out_rgb[i] / 3u);

    uint16_t local_y = (uint16_t)(y - (H - 20u)); // 0..19
    if (local_y >= 3u && local_y < 17u) {
      uint8_t font_row = (uint8_t)((local_y - 3u) / 2u); // 0..6
      size_t slen = strlen(s_overlay);
      if (slen > 26u) slen = 26u;
      uint16_t start_x = (uint16_t)((320u - slen * 12u) / 2u);
      for (size_t ci = 0; ci < slen; ci++) {
        uint8_t ch = (uint8_t)s_overlay[ci];
        if (ch < 0x20u || ch > 0x7Eu) ch = '?';
        const uint8_t* glyph = FONT5x7[ch - 0x20u];
        for (uint8_t col = 0; col < 5u; col++) {
          if ((glyph[col] >> font_row) & 1u) {
            uint16_t px = (uint16_t)(start_x + ci * 12u + col * 2u);
            for (uint8_t dx = 0; dx < 2u && (px + dx) < 320u; dx++) {
              uint16_t idx = (uint16_t)((px + dx) * 3u);
              out_rgb[idx + 0] = 255; // Ярко-жёлтый текст (R=255, G=245, B=40)
              out_rgb[idx + 1] = 245;
              out_rgb[idx + 2] = 40;
            }
          }
        }
      }
    }
  }
}

bool sstv_load_message(const char* msg) {
  s_overlay[0] = 0;
  s_pic_id = 0;
  if (!msg) return true;
  while (*msg == ' ') msg++;
  if (msg[0] == '#' && msg[1] >= '0' && msg[1] <= '3') {
    s_pic_id = (uint8_t)(msg[1] - '0');
    msg += 2;
    while (*msg == ' ') msg++;
  }
  if (*msg && strcasecmp(msg, "RAW") != 0 && strcasecmp(msg, "NONE") != 0) {
    strncpy(s_overlay, msg, sizeof(s_overlay) - 1);
    s_overlay[sizeof(s_overlay) - 1] = 0;
  }
  return true;
}

static uint16_t sstv_encode(const char* msg, uint8_t* tones, uint16_t buf_size) {
  (void)tones; (void)buf_size;
  return sstv_load_message(msg) ? kSpecs[s_sub].height : 0;
}

static void sstv_start(uint64_t t0_us) {
  s_t0         = t0_us;
  s_elapsed_us = 0;
  s_phase      = 0;
  s_vis_step   = 0;
  s_row        = 0;
  s_substep    = 0;
  s_pix        = 0;
  s_last_tone  = -1;
  s_finished   = false;
  if (vfo_active_backend() == VFO_BACKEND_SI5351) si5351_set_fast_i2c(true);
  if (s_overlay[0]) {
    for (const char* p = s_overlay; *p; p++) disp_putc(*p);
  }
  gui_status_set_char(0, 0, kSpecs[s_sub].height);
}

static bool sstv_service(void) {
  if (s_finished) return true;
  uint64_t now = time_us_64();
  if (now < s_t0 + s_elapsed_us) return true;

  if (!vfo_is_keyed()) {
    if (!vfo_key(true)) { diag_event(EV_TX_ABORT, TX_STOP_VFO_ERROR); return false; }
  }

  const SstvSpec& sp = kSpecs[s_sub];

  // Фаза 0: заголовок калибровки + 10-битный VIS-код (13 шагов)
  if (s_phase == 0) {
    uint8_t vis = sp.vis;
    uint8_t par = (uint8_t)(__builtin_parity((unsigned)(vis & 0x7Fu)) & 1u);
    uint8_t vis8 = (uint8_t)((vis & 0x7Fu) | (par << 7));

    if (s_vis_step == 0)      { set_tone_fast(TONE_BLACK + 64);  s_elapsed_us += 300000ULL; }
    else if (s_vis_step == 1) { set_tone_fast(TONE_SYNC);        s_elapsed_us += 10000ULL;  }
    else if (s_vis_step == 2) { set_tone_fast(TONE_BLACK + 64);  s_elapsed_us += 300000ULL; }
    else if (s_vis_step == 3) { set_tone_fast(TONE_SYNC);        s_elapsed_us += 30000ULL;  }
    else if (s_vis_step >= 4 && s_vis_step <= 11) {
      uint8_t bit = (vis8 >> (s_vis_step - 4u)) & 1u;
      set_tone_fast(bit ? TONE_SYNC : TONE_VIS0);
      s_elapsed_us += 30000ULL;
    } else {
      set_tone_fast(TONE_SYNC);
      s_elapsed_us += 30000ULL;
      s_phase   = 1;
      s_row     = 0;
      s_substep = 0;
      s_pix     = 0;
      sstv_render_row(0, s_line_rgb);
      if (s_sub == SSTV_R36 || s_sub == SSTV_PD50 || s_sub == SSTV_PD90 || s_sub == SSTV_PD120) {
        sstv_render_row(1, s_line_next);
      }
      return true;
    }
    s_vis_step++;
    led_tx(true);
    return true;
  }

  // Фаза 1: передача строк изображения (вся строка идёт без прерывания на USB CDC)
  if (s_phase == 1) {
    while (!s_finished) {
      if (s_row >= sp.height) {
        s_finished = true;
        if (vfo_active_backend() == VFO_BACKEND_SI5351) si5351_set_fast_i2c(false);
        vfo_key(false);
        led_tx(false);
        if (Serial) Serial.println(F("[SSTV] TX complete"));
        return true;
      }

      while (time_us_64() < s_t0 + s_elapsed_us) {
        tight_loop_contents();
      }

      // Режимы Robot 8 B/W и Robot 12 B/W (по QSSTV modeBW: Y -> FP 1500 -> Sync 1200 -> BP 1500)
      if (s_sub == SSTV_BW8 || s_sub == SSTV_BW12) {
        if (s_substep == 0) {
          // 160 пикселей яркости Y (берём каждый 2-й пиксель из 320-пиксельной строки)
          uint16_t px = (uint16_t)(s_pix * 2u);
          uint8_t r = s_line_rgb[px * 3 + 0];
          uint8_t g = s_line_rgb[px * 3 + 1];
          uint8_t b = s_line_rgb[px * 3 + 2];
          uint8_t yv = (uint8_t)(16 + ((66 * r + 129 * g + 25 * b + 128) >> 8));
          set_tone_fast(val_to_tone(yv));
          s_elapsed_us += sp.chan_us / 160u;
          if (++s_pix >= 160u) { s_pix = 0; s_substep = 1; }
        } else if (s_substep == 1) {
          set_tone_fast(TONE_BLACK); // Front Porch 1500 Гц
          s_elapsed_us += sp.sep_us;
          s_substep = 2;
        } else if (s_substep == 2) {
          set_tone_fast(TONE_SYNC);  // Sync 1200 Гц (6 мс)
          s_elapsed_us += sp.sync_us;
          s_substep = 3;
        } else {
          set_tone_fast(TONE_BLACK); // Back Porch 1500 Гц
          s_elapsed_us += sp.porch_us;
          s_row++;
          s_substep = 0;
          wd_report(WD_CH_MAIN_LOOP);
          if (s_row < sp.height) {
            sstv_render_row(s_row, s_line_rgb);
            if ((s_row & 7u) == 0) gui_status_set_char(0, s_row, sp.height);
          }
          return true;
        }
        continue;
      }

      // Режимы PD 50 / PD 90 / PD 120 (Sync -> Porch -> Y0 -> Cr -> Cb -> Y1 — пара строк за цикл)
      if (s_sub == SSTV_PD50 || s_sub == SSTV_PD90 || s_sub == SSTV_PD120) {
        if (s_substep == 0)      { set_tone_fast(TONE_SYNC);  s_elapsed_us += sp.sync_us;  s_substep = 1; }
        else if (s_substep == 1) { set_tone_fast(TONE_BLACK); s_elapsed_us += sp.porch_us; s_substep = 2; s_pix = 0; }
        else if (s_substep == 2 || s_substep == 5) {
          const uint8_t* rowp = (s_substep == 2) ? s_line_rgb : s_line_next;
          uint8_t r = rowp[s_pix * 3 + 0];
          uint8_t g = rowp[s_pix * 3 + 1];
          uint8_t b = rowp[s_pix * 3 + 2];
          uint8_t yv = (uint8_t)(16 + ((66 * r + 129 * g + 25 * b + 128) >> 8));
          set_tone_fast(val_to_tone(yv));
          s_elapsed_us += sp.chan_us / 320u;
          if (++s_pix >= 320u) {
            s_pix = 0;
            if (s_substep == 2) { s_substep = 3; }
            else {
              s_row += 2u;
              s_substep = 0;
              wd_report(WD_CH_MAIN_LOOP);
              if (s_row < sp.height) {
                sstv_render_row(s_row, s_line_rgb);
                if ((uint16_t)(s_row + 1u) < sp.height) sstv_render_row((uint16_t)(s_row + 1u), s_line_next);
                if ((s_row & 7u) == 0) gui_status_set_char(0, s_row, sp.height);
              }
              return true;
            }
          }
        } else {
          // Усреднённая цветность Cr (s_substep==3) или Cb (s_substep==4) по паре строк
          uint16_t r = ((uint16_t)s_line_rgb[s_pix * 3 + 0] + s_line_next[s_pix * 3 + 0]) >> 1;
          uint16_t g = ((uint16_t)s_line_rgb[s_pix * 3 + 1] + s_line_next[s_pix * 3 + 1]) >> 1;
          uint16_t b = ((uint16_t)s_line_rgb[s_pix * 3 + 2] + s_line_next[s_pix * 3 + 2]) >> 1;
          int cv = (s_substep == 3)
                   ? (128 + ((112 * (int)r - 94 * (int)g - 18 * (int)b + 128) >> 8))
                   : (128 + ((-38 * (int)r - 74 * (int)g + 112 * (int)b + 128) >> 8));
          if (cv < 0) cv = 0;
          if (cv > 255) cv = 255;
          set_tone_fast(val_to_tone((uint8_t)cv));
          s_elapsed_us += sp.chan_us / 320u;
          if (++s_pix >= 320u) { s_pix = 0; s_substep++; }
        }
        continue;
      }

      // Режим Wraase SC2-180 (Sync -> Porch -> R -> G -> B без разделителей)
      if (s_sub == SSTV_SC180) {
        if (s_substep == 0)      { set_tone_fast(TONE_SYNC);  s_elapsed_us += sp.sync_us;  s_substep = 1; }
        else if (s_substep == 1) { set_tone_fast(TONE_BLACK); s_elapsed_us += sp.porch_us; s_substep = 2; s_pix = 0; }
        else {
          uint8_t ch = (uint8_t)(s_substep - 2u); // 0=R, 1=G, 2=B
          set_tone_fast(val_to_tone(s_line_rgb[s_pix * 3 + ch]));
          s_elapsed_us += sp.chan_us / 320u;
          if (++s_pix >= 320u) {
            s_pix = 0;
            if (s_substep < 4) { s_substep++; }
            else {
              s_row++;
              s_substep = 0;
              wd_report(WD_CH_MAIN_LOOP);
              if (s_row < sp.height) {
                sstv_render_row(s_row, s_line_rgb);
                if ((s_row & 7u) == 0) gui_status_set_char(0, s_row, sp.height);
              }
              return true;
            }
          }
        }
        continue;
      }

      // Режимы Martin M1/M2 (Sync -> Porch -> G -> Sep -> B -> Sep -> R -> Sep)
      if (s_sub == SSTV_M1 || s_sub == SSTV_M2) {
        if (s_substep == 0)      { set_tone_fast(TONE_SYNC);  s_elapsed_us += sp.sync_us;  s_substep = 1; }
        else if (s_substep == 1) { set_tone_fast(TONE_BLACK); s_elapsed_us += sp.porch_us; s_substep = 2; s_pix = 0; }
        else if (s_substep == 2 || s_substep == 4 || s_substep == 6) {
          uint8_t ch = (s_substep == 2) ? 1u : (s_substep == 4) ? 2u : 0u;
          set_tone_fast(val_to_tone(s_line_rgb[s_pix * 3 + ch]));
          s_elapsed_us += sp.chan_us / 320u;
          if (++s_pix >= 320u) { s_pix = 0; s_substep++; }
        } else {
          set_tone_fast(TONE_BLACK);
          s_elapsed_us += sp.sep_us;
          if (s_substep < 7) s_substep++;
          else {
            s_row++;
            s_substep = 0;
            wd_report(WD_CH_MAIN_LOOP);
            if (s_row < sp.height) {
              sstv_render_row(s_row, s_line_rgb);
              if ((s_row & 7u) == 0) gui_status_set_char(0, s_row, sp.height);
            }
            return true;
          }
        }
        continue;
      }

      // Режимы Scottie S1/S2/DX (Sep -> G -> Sep -> B -> Sync -> Porch -> R)
      if (s_sub == SSTV_S1 || s_sub == SSTV_S2 || s_sub == SSTV_SDX) {
        if (s_substep == 0)      { set_tone_fast(TONE_BLACK); s_elapsed_us += sp.sep_us;   s_substep = 1; s_pix = 0; }
        else if (s_substep == 1) {
          set_tone_fast(val_to_tone(s_line_rgb[s_pix * 3 + 1]));
          s_elapsed_us += sp.chan_us / 320u;
          if (++s_pix >= 320u) { s_pix = 0; s_substep = 2; }
        } else if (s_substep == 2) { set_tone_fast(TONE_BLACK); s_elapsed_us += sp.sep_us;   s_substep = 3; s_pix = 0; }
        else if (s_substep == 3) {
          set_tone_fast(val_to_tone(s_line_rgb[s_pix * 3 + 2]));
          s_elapsed_us += sp.chan_us / 320u;
          if (++s_pix >= 320u) { s_pix = 0; s_substep = 4; }
        } else if (s_substep == 4) { set_tone_fast(TONE_SYNC);  s_elapsed_us += sp.sync_us;  s_substep = 5; }
        else if (s_substep == 5) { set_tone_fast(TONE_BLACK); s_elapsed_us += sp.porch_us; s_substep = 6; s_pix = 0; }
        else {
          set_tone_fast(val_to_tone(s_line_rgb[s_pix * 3 + 0]));
          s_elapsed_us += sp.chan_us / 320u;
          if (++s_pix >= 320u) {
            s_pix = 0;
            s_row++;
            s_substep = 0;
            wd_report(WD_CH_MAIN_LOOP);
            if (s_row < sp.height) {
              sstv_render_row(s_row, s_line_rgb);
              if ((s_row & 7u) == 0) gui_status_set_char(0, s_row, sp.height);
            }
            return true;
          }
        }
        continue;
      }

      // Режимы Robot 36 и Robot 72 (Sync -> Porch -> Y -> Sep -> Chroma)
      if (s_substep == 0)      { set_tone_fast(TONE_SYNC);  s_elapsed_us += sp.sync_us;  s_substep = 1; }
      else if (s_substep == 1) { set_tone_fast(TONE_BLACK); s_elapsed_us += sp.porch_us; s_substep = 2; s_pix = 0; }
      else if (s_substep == 2) {
        uint8_t r = s_line_rgb[s_pix * 3 + 0];
        uint8_t g = s_line_rgb[s_pix * 3 + 1];
        uint8_t b = s_line_rgb[s_pix * 3 + 2];
        uint8_t yv = (uint8_t)(16 + ((66 * r + 129 * g + 25 * b + 128) >> 8));
        set_tone_fast(val_to_tone(yv));
        s_elapsed_us += sp.chan_us / 320u;
        if (++s_pix >= 320u) { s_pix = 0; s_substep = 3; }
      } else if (s_substep == 3) {
        bool even = ((s_row & 1u) == 0);
        set_tone_fast((s_sub == SSTV_R72 || even) ? TONE_BLACK : TONE_WHITE);
        s_elapsed_us += sp.sep_us;
        s_substep = 4;
      } else if (s_substep == 4) {
        set_tone_fast(TONE_BLACK + 64);
        s_elapsed_us += 1500ULL;
        s_substep = 5;
        s_pix = 0;
      } else if (s_sub == SSTV_R72 && s_substep == 6) {
        set_tone_fast(TONE_WHITE);
        s_elapsed_us += sp.sep_us;
        s_substep = 7;
      } else if (s_sub == SSTV_R72 && s_substep == 7) {
        set_tone_fast(TONE_BLACK + 64);
        s_elapsed_us += 1500ULL;
        s_substep = 8;
        s_pix = 0;
      } else {
        uint8_t r = s_line_rgb[s_pix * 3 + 0];
        uint8_t g = s_line_rgb[s_pix * 3 + 1];
        uint8_t b = s_line_rgb[s_pix * 3 + 2];
        bool send_cr = (s_sub == SSTV_R72) ? (s_substep == 5) : ((s_row & 1u) == 0);
        int cv = send_cr ? (128 + ((112 * r - 94 * g - 18 * b + 128) >> 8))
                         : (128 + ((-38 * r - 74 * g + 112 * b + 128) >> 8));
        if (cv < 0) cv = 0;
        if (cv > 255) cv = 255;
        set_tone_fast(val_to_tone((uint8_t)cv));
        s_elapsed_us += sp.chroma_us / 320u;
        if (++s_pix >= 320u) {
          s_pix = 0;
          if (s_sub == SSTV_R72 && s_substep == 5) {
            s_substep = 6;
          } else {
            s_row++;
            s_substep = 0;
            wd_report(WD_CH_MAIN_LOOP);
            if (s_row < sp.height) {
              sstv_render_row(s_row, s_line_rgb);
              if ((s_row & 7u) == 0) gui_status_set_char(0, s_row, sp.height);
            }
            return true;
          }
        }
      }
    }
  }
  return true;
}

static void sstv_abort(void) {
  s_finished = true;
  if (vfo_active_backend() == VFO_BACKEND_SI5351) si5351_set_fast_i2c(false);
  vfo_key(false);
  led_tx(false);
}

static bool sstv_is_finished(void) { return s_finished; }

static const Mode s_sstv = {
  .desc = sstv_desc, .encode = sstv_encode, .start = sstv_start,
  .service = sstv_service, .abort = sstv_abort, .is_finished = sstv_is_finished,
};

const Mode* mode_sstv(void) { return &s_sstv; }

