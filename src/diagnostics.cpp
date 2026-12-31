// ============================================================================  
// src/diagnostics.cpp — единая система диагностики метео-маяка  
// Кольцевой журнал событий в RAM, причина сброса, счётчики ошибок.  
// ============================================================================  
  
#include "diagnostics.h"  
#include "hardware/watchdog.h"  
#include "rtc.h"                    // rtc_epoch — метка времени события    
#include "storage/log_ring.h"       // log_ring_append_ev — журнал во Flash 

// Внешний флаг отладки из SET.TXT (config.h / config_parser)  
extern bool debug_flag;  
  
// ----------------------------------------------------------------------------  
// Хранилище  
// ----------------------------------------------------------------------------  
static DiagRecord   s_log[DIAG_LOG_SIZE];  
static uint8_t      s_log_head  = 0;    // индекс следующей записи  
static uint8_t      s_log_count = 0;    // число валидных записей (<= SIZE)  
static DiagCounters s_counters  = {};  
static ResetCause   s_reset     = RESET_UNKNOWN;  
  
// ----------------------------------------------------------------------------  
// Имена событий для Serial  
// ----------------------------------------------------------------------------  
static const char* const s_event_names[] = {  
  "BOOT",           "SELFTEST_OK",   "SELFTEST_FAIL",  
  "RTC_ERROR",      "SENSOR_ERROR",  
  "VFO_DDS_READY",  "VFO_SI5351_READY", "VFO_SWITCH", "VFO_NONE",  
  "TX_START",       "TX_FINISH",     "TX_ABORT",  
  "CONFIG_CHANGED", "FLASH_ERROR",   "I2C_ERROR",  
  "WATCHDOG_RESET", "RECOVERY_OK",   "RECOVERY_FAIL",  
  "STATE_CHANGE",   "SLEEP_ENTER",   "SLEEP_EXIT"  
};  
static_assert(sizeof(s_event_names) / sizeof(s_event_names[0]) == EV_COUNT,  
              "s_event_names не соответствует DiagEvent");  
  
// ----------------------------------------------------------------------------  
// Определение причины сброса по watchdog_hw->reason  
// ----------------------------------------------------------------------------  
static ResetCause detect_reset_cause() {  
  // RP2040: watchdog_hw->reason — биты 0 (TIMER), 1 (FORCE), 2 (TIMER_WAIT)  
  uint32_t r = watchdog_hw->reason;  
  if (r & 0x07) return RESET_WATCHDOG;  
  // Точное различие POR/RUN/SOFTWARE на RP2040 недоступно без доп. логики —  
  // фиксируем POWER_ON как общий случай «чистого» старта.  
  return RESET_POWER_ON;  
}  
  
// ----------------------------------------------------------------------------  
// API  
// ----------------------------------------------------------------------------  
void diag_init() {  
  s_reset = detect_reset_cause();  
  memset(s_log, 0, sizeof(s_log));  
  s_log_head = s_log_count = 0;  
  s_counters = {};  
  
  diag_event(EV_BOOT, (uint8_t)s_reset);  
  if (s_reset == RESET_WATCHDOG) {  
    diag_event(EV_WATCHDOG_RESET, 0);  
    s_counters.watchdog_resets++;  
  }  
}  
  
// События, не пишущиеся во Flash-журнал: служебные переходы автомата.  
// В RAM и Serial идут все — для живой отладки; Flash бережём от шума:  
// при S15 каждая TX давала 6 записей (~1400/час), из них 4 — STATE_CHANGE.  
static bool diag_flash_worthy(uint8_t event) {  
  return event != EV_STATE_CHANGE;  
}  
  
static void diag_format_human(uint8_t event, uint8_t arg, char* out, size_t n) {
  switch (event) {
    case EV_BOOT:
      snprintf(out, n, "Запуск системы (%s)",
               arg == 1 ? "подача питания" : arg == 3 ? "программный рестарт" : "старт");
      break;
    case EV_WATCHDOG_RESET:
      snprintf(out, n, "Сработал сторожевой таймер (Watchdog)");
      break;
    case EV_SELFTEST_OK:
      if (arg == 10)      snprintf(out, n, "Полный скан I2C и таблица устройств обновлены");
      else if (arg == 11) snprintf(out, n, "Самодиагностика шин и частот пройдена");
      else if (arg == 0)  snprintf(out, n, "Загрузка завершена, все подсистемы готовы");
      else                snprintf(out, n, "Самодиагностика ОК (этап %u)", (unsigned)arg);
      break;
    case EV_SELFTEST_FAIL:
      snprintf(out, n, "Ошибка самодиагностики (устройство #%u не отвечает)", (unsigned)arg);
      break;
    case EV_VFO_DDS_READY:
      snprintf(out, n, "Синтезатор частоты (прямой DDS) готов");
      break;
    case EV_VFO_SI5351_READY:
      snprintf(out, n, "Синтезатор частоты (Si5351) готов");
      break;
    case EV_VFO_NONE:
      snprintf(out, n, "ВНИМАНИЕ: ни один генератор ВЧ не готов, TX заблокирован");
      break;
    case EV_TX_START:
      if (arg == 0xFF) snprintf(out, n, "Старт ручной передачи");
      else             snprintf(out, n, "Старт задачи расписания #%u", (unsigned)arg);
      break;
    case EV_TX_FINISH:
      if (arg == 0xFF) snprintf(out, n, "Ручная передача завершена");
      else             snprintf(out, n, "Задача расписания #%u завершена", (unsigned)arg);
      break;
    case EV_TX_ABORT:
      snprintf(out, n, "Передача прервана (код причины 0x%02X)", (unsigned)arg);
      break;
    case EV_CONFIG_CHANGED:
      snprintf(out, n, "Конфигурация обновлена и сохранена во Flash");
      break;
    case EV_FLASH_ERROR:
      snprintf(out, n, "Ошибка записи во Flash (код 0x%02X)", (unsigned)arg);
      break;
    case EV_RTC_ERROR:
      snprintf(out, n, "Ошибка часов реального времени (RTC)");
      break;
    case EV_STATE_CHANGE: {
      // Фильтруем промежуточные шаги автомата, оставляем ключевые состояния
      uint8_t to_st = arg % 10;
      if (to_st == 2)      snprintf(out, n, "Режим: ОЖИДАНИЕ (IDLE)");
      else if (to_st == 6) snprintf(out, n, "Режим: ПОДГОТОВКА ТРАКТА (PREPARE)");
      else if (to_st == 7) snprintf(out, n, "Режим: В ЭФИРЕ / ОЖИДАНИЕ СЛОТА (TX)");
      else                 out[0] = 0; // остальные переходы не печатаем
      break;
    }
    default:
      snprintf(out, n, "%s (код=%u)", s_event_names[event], (unsigned)arg);
      break;
  }
}

void diag_event(uint8_t event, uint8_t arg) {      
  if (event >= EV_COUNT) return;      
      
  DiagRecord* rec = &s_log[s_log_head];      
  rec->uptime_s = millis() / 1000UL;      
  rec->event    = event;      
  rec->arg      = arg;      
      
  s_log_head = (s_log_head + 1) % DIAG_LOG_SIZE;      
  if (s_log_count < DIAG_LOG_SIZE) s_log_count++;      
      
  if (diag_flash_worthy(event))  
    log_ring_append_ev(event, arg, rec->uptime_s);      
      
  if (debug_flag && Serial) {
    char msg[96];
    diag_format_human(event, arg, msg, sizeof(msg));
    if (msg[0] == 0) return;
    uint16_t y; uint8_t mo, d, h, mi, se, wd;
    if (rtc_get_datetime(&y, &mo, &d, &h, &mi, &se, &wd) && y >= 2024) {
      Serial.printf("[%02u:%02u:%02u] %s\n",
                    (unsigned)h, (unsigned)mi, (unsigned)se, msg);
    } else {
      Serial.printf("[+%4lus] %s\n",
                    (unsigned long)rec->uptime_s, msg);
    }
  }      
}
  
// Насыщающийся инкремент — счётчик не переполняется  
static void sat_inc(uint8_t* c) { if (*c < 0xFF) (*c)++; }  
  
void diag_count_i2c_error()                 { sat_inc(&s_counters.i2c_errors); }  
void diag_count_tx_abort()                  { sat_inc(&s_counters.tx_aborts); }  
void diag_count_flash_error()               { sat_inc(&s_counters.flash_errors); }  
void diag_count_rtc_error()                 { sat_inc(&s_counters.rtc_errors); }  
  
void diag_count_vfo_error(uint8_t backend) {  
  // backend: VfoBackendId — 1=DDS, 2=SI5351 (vfo_iface.h)  
  if (backend == 1)      sat_inc(&s_counters.vfo_dds_errors);  
  else if (backend == 2) sat_inc(&s_counters.vfo_si_errors);  
}  
  
ResetCause          diag_reset_cause() { return s_reset; }  
const DiagCounters& diag_counters()    { return s_counters; }  
uint8_t             diag_log_count()   { return s_log_count; }  
const DiagRecord*   diag_log()         { return s_log; }  
  
const char* diag_event_name(uint8_t event) {  
  return (event < EV_COUNT) ? s_event_names[event] : "UNKNOWN";  
}  
  
const char* diag_reset_cause_name() {  
  switch (s_reset) {  
    case RESET_POWER_ON:  return "POWER_ON";  
    case RESET_RUN_PIN:   return "RUN_PIN";  
    case RESET_WATCHDOG:  return "WATCHDOG";  
    case RESET_SOFTWARE:  return "SOFTWARE";  
    default:              return "UNKNOWN";  
  }  
}  
  
void diag_print_log() {  
  Serial.printf("=== Журнал диагностики (%u записей) ===\n", s_log_count);  
  Serial.printf("Причина сброса: %s\n", diag_reset_cause_name());  
  Serial.printf("Ошибки: I2C=%u DDS=%u SI=%u TX_ABORT=%u FLASH=%u RTC=%u WD=%u\n",  
                s_counters.i2c_errors, s_counters.vfo_dds_errors,  
                s_counters.vfo_si_errors, s_counters.tx_aborts,  
                s_counters.flash_errors, s_counters.rtc_errors,  
                s_counters.watchdog_resets);  
  
  // Печать от самой старой записи к новой  
  uint8_t start = (s_log_count < DIAG_LOG_SIZE)  
                  ? s_log_head : 0;   // буфер не заполнен — с нуля  
  if (s_log_count == DIAG_LOG_SIZE) start = s_log_head; // самая старая  
  
  for (uint8_t i = 0; i < s_log_count; i++) {  
    const DiagRecord* r = &s_log[(start + i) % DIAG_LOG_SIZE];  
    Serial.printf("  [%8lus] %-16s arg=%u\n",  
                  (unsigned long)r->uptime_s,  
                  diag_event_name(r->event), (unsigned)r->arg);  
  }  
}  
