#pragma once
// ============================================================================
// src/modes/ax25.h — мода AX.25 (APRS-совместимый UI-кадр, AFSK Bell 202)
// Порт ax25_modem.cpp из RP2040_beacon под неблокирующий контракт Mode.
// ============================================================================

#include "mode_iface.h"

// Таблица бэкенда мода AX.25
const Mode* mode_ax25(void);

// Загрузка payload UI-кадра. Адреса dest/src берутся из hw_cfg
// (AX25_DEST_CALL, AX25_DEST_SSID) и tx_cfg.callsign.
// Возвращает false, если payload пуст или не влез в AX25_MAX_PAYLOAD.
bool ax25_load_message(const char* payload);

// Подготовка двухтональной сетки Bell 202 вокруг центральной частоты.
// mark = freq - 100 Гц, space = freq + 100 Гц (разнос 200 Гц, 300 бод).
// Вызывается из st_tx_prepare перед vfo_prepare_grid.
void ax25_set_submode(uint32_t submode); // 300 (КВ 200 Гц, дефолт) или 1200 (УКВ 1000 Гц)
void ax25_prepare_frequencies(uint32_t center_hz, bool invert);


