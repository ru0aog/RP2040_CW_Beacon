#pragma once
// ============================================================================
// src/modes/sstv.h — мода SSTV (Robot 36/72, Martin M1/M2, Scottie S1/S2)
// Работает на Core 0 из PIC.BMP во Flash (0 байт RAM) с наложением телеметрии.
// Параметр submode:
//   8          -> Robot 8 B/W (VIS 2, 160x120, ч/б 8 с)
//   6          -> Robot 12 B/W (VIS 6, 160x120, ч/б 12 с)
//   36 (или 0) -> Robot 36 (VIS 8, 320x240)
//   72         -> Robot 72 (VIS 12, 320x240)
//   1          -> Martin M1 (VIS 44, 320x256)
//   2          -> Martin M2 (VIS 40, 320x256)
//   11         -> Scottie S1 (VIS 60, 320x256)
//   12         -> Scottie S2 (VIS 56, 320x256)
//   76         -> Scottie DX (VIS 76, 320x256)
//   50         -> PD 50 (VIS 93, 320x256)
//   90         -> PD 90 (VIS 99, 320x256)
//   120        -> PD 120 (VIS 95, 640x496 HD, 126 с)
//   181        -> PD 180 (VIS 96, 640x496 HD, 187 с)
//   3          -> Pasokon P3 (VIS 113, 640x496 HD, 203 с)
//   180        -> Wraase SC2-180 (VIS 55, 320x256)
// ============================================================================

#include "mode_iface.h"

const Mode* mode_sstv(void);
void sstv_set_submode(uint32_t submode);
bool sstv_load_message(const char* msg);

