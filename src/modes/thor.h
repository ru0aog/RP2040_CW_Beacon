#pragma once
// ============================================================================
// src/modes/thor.h — мода THOR 8/11 (18 тонов, FEC K=7, перемежитель 4×10,
// IFK+ +2). THOR 11: 10.7666 Гц, 92879 мкс, RSID 143.
// THOR 8: 15.625 Гц, 128000 мкс, RSID 86.
// ============================================================================

#include "mode_iface.h"

const Mode* mode_thor(void);     // THOR 11 (по умолчанию)
const Mode* mode_thor8(void);    // THOR 8

// Загрузка текста и кодирование в последовательность тонов (до start()).
bool thor_load_message(const char* msg);
bool thor8_load_message(const char* msg);

