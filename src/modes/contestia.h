#pragma once
// ============================================================================
// src/modes/contestia.h — мода Contestia 8/250 (Walsh 32, scramble 0xEDB88320)
// ============================================================================

#include "mode_iface.h"

const Mode* mode_contestia(void);

bool contestia_load_message(const char* msg);

