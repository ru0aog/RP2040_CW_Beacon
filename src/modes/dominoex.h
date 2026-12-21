#pragma once
// ============================================================================
// src/modes/dominoex.h — мода DominoEX 8 (18 тонов, 15.625 Гц, 128 мс,
// nibble-varicode, IFK+ +2, RSID 86). Неблокирующий Mode-контракт.
// Порт из thor_modem.cpp (RP2040_beacon).
// ============================================================================

#include "mode_iface.h"

const Mode* mode_dominoex(void);

// Загрузка текста и кодирование в последовательность тонов (до start()).
bool dominoex_load_message(const char* msg);

