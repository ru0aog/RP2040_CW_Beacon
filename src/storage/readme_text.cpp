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
  "PIC_01.BMP  — пользовательская картинка SSTV для слота #1\r\n"
  "PIC_02.BMP, PIC_03.BMP — слоты #2 и #3 (появляются автоматически,\r\n"
  "              если объём Flash платы >= 4 МБ; на 2 МБ доступен #1)\r\n"
  "\r\n"
  "Как записать и использовать картинки SSTV:\r\n"
  "1. Откройте панель управления (beacon_panel.py -> кнопка «Картинка»):\r\n"
  "   выберите любое фото (JPG/PNG/BMP), разрешение 320x256 или 640x496 HD,\r\n"
  "   укажите слот (#1..#3) и нажмите «Записать слот на маяк».\r\n"
  "2. Либо скопируйте готовый файл 24-bit BMP (от 16x16 до 640x496,\r\n"
  "   без сжатия, до 936 КБ) поверх PIC_01..03.BMP на USB-диске.\r\n"
  "   При передаче прошивка сама масштабирует картинку под любую моду.\r\n"
  "3. В тексте сообщения SSTV укажите префикс #1, #2 или #3 для выбора\r\n"
  "   нужного слота (например: #1 DE {CALL}/B {LOC}); текст после префикса\r\n"
  "   выводится бегущей плашкой телеметрии внизу кадра.\r\n"
  "\r\n"
  "Поддерживаемые моды (20):\r\n"
  "CW (5..60 WPM), RTTY (45.45..300 бод), HELL, JTTY,\r\n"
  "FT8 / FT4 / JS8, WSPR (0..37 дБм), AX.25 (300/1200 бод),\r\n"
  "BPSK (31..1000), QRSS / DFCW / FSKCW, MFSK (4..128),\r\n"
  "FSQ, IFKP, NAVTEX, Contestia, DominoEX, Olivia,\r\n"
  "THOR (Micro..100), SSTV (18 стандартов, вкл. PD120..290 HD),\r\n"
  "WHELL (текст на водопаде 7x14 и 16x24), RSID, SEQ.\r\n"
  "Кириллица UTF-8 поддерживается в CW, RTTY, JTTY, HELL, PSK, WHELL.\r\n"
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

