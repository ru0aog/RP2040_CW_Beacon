// ============================================================================
// src/storage/readme_text.cpp — README.TXT во Flash (rodata, 0 байт RAM, до 24 КБ)
// ============================================================================

#include "config_parser.h"
#include "../config.h"

static const char kReadmeFlash[] =
  BCN_NAME " " BCN_VER " (" BCN_DAT ")\r\n"
  "========= Мультимодовый КВ/УКВ-маяк и CW-передатчик =========\r\n"
  "Автономный маяк и телеграфный передатчик на базе RP2040:\r\n"
  "прямой синтез ВЧ-сигнала (GPOUT до 256 МГц / PIO-DDS) или\r\n"
  "работа через внешний синтезатор Si5351 по шине I2C.\r\n"
  "\r\n"
  "Файлы на виртуальном USB-диске:\r\n"
  "SET.TXT     — настройки пинов, питания, ФНЧ, ключа, GPS и VFO\r\n"
  "TX.TXT      — позывной, QTH-локатор, шаблон [MSG] и задачи\r\n"
  "DEVICES.TBL — таблица найденных I2C-устройств (не править)\r\n"
  "LOG.TXT     — кольцевой журнал событий, передач и замеров\r\n"
  "SHEM.GIF    — схема подключения\r\n"
  "\r\n"
  "Поддерживаемые моды (13):\r\n"
  "CW (5..60 WPM), RTTY (45.45/50/75+ бод), JTTY, Feld Hell,\r\n"
  "WHELL (водопад), AX25 (APRS 300 бод), Olivia, Contestia,\r\n"
  "MFSK (4..128), THOR (4..22), DominoEX (4..22), FSQ, IFKP.\r\n"
  "Кириллица UTF-8 поддерживается в CW, RTTY и JTTY.\r\n"
  "\r\n"
  "Макросы в [MSG] и тексте задач:\r\n"
  "  {CALL} {LOC} {GPS} {GLOC} {FREQ} {MODE} {WPM} {SEQ}\r\n"
  "  {TIME} {DATE} {UP} {TEMP} (DS18B20 -> DS3231)\r\n"
  "  секвенсор: {RSID} {CAR=с} {PAUSE=с} {REP=N}\r\n"
  "\r\n"
  "Автономное управление (валкодер + OLED 128x32):\r\n"
  "  - Тумблер [PIN_MODE_SW] на GND: режим CW-передатчика\r\n"
  "    (поразрядная перестройка, двойной клик — скорость WPM,\r\n"
  "    среднее удержание — меню CW, 3 с — блокировка).\r\n"
  "  - Тумблер разомкнут: режим Маяка (карусель: Статус,\r\n"
  "    Часы UTC, Телеметрия/GPS, Задачи TX.TXT + клик пуска).\r\n"
  "\r\n"
  "После правки SET.TXT / TX.TXT сохраните файл и дождитесь\r\n"
  "применения конфигурации во Flash (~1.5 с).\r\n";

static const uint32_t kReadmeMaxBytes = 48u * 512u; // 24 КБ (FM_README_CLUSTERS)

const uint8_t* fm_readme_data(uint32_t* len) {
  uint32_t n = (uint32_t)(sizeof(kReadmeFlash) - 1u);
  if (n > kReadmeMaxBytes) n = kReadmeMaxBytes;
  if (len) *len = n;
  return (const uint8_t*)kReadmeFlash;
}

void fm_default_readme_txt(uint8_t* buf, uint32_t* out_len) {
  uint32_t n = 0;
  const uint8_t* p = fm_readme_data(&n);
  if (out_len) *out_len = n;
  if (buf && n > 0) memcpy(buf, p, n);
}

