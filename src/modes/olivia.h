#pragma once
// ============================================================================
// src/modes/olivia.h — мода Olivia 8/250 (Walsh 64, scramble, 8 тонов)
// ============================================================================

#include "mode_iface.h"

const Mode* mode_olivia(void);

// Загрузка текста и кодирование в последовательность тонов (до start()).
bool olivia_load_message(const char* msg);

