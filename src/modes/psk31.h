#pragma once
// ============================================================================
// src/modes/psk31.h — мода BPSK31 (31.25 бод, Varicode, фазовая манипуляция 180°)
// ============================================================================

#include "mode_iface.h"

const Mode* mode_psk31(void);
void psk31_set_submode(uint32_t submode); // 31 (BPSK31, дефолт), 63 (BPSK63)
bool psk31_load_message(const char* msg);

