#pragma once
// ============================================================================
// src/modes/mfsk16.h — мода MFSK16 (16 тонов, 15.625 Гц, 64 мс, FEC K=7,
// перемежитель 4×10, Gray, RSID 57).
// ============================================================================

#include "mode_iface.h"

const Mode* mode_mfsk16(void);

bool mfsk16_load_message(const char* msg);

