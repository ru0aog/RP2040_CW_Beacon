#pragma once  
// ============================================================================  
// src/keyer.h — внешний телеграфный ключ (кейер)  
// Режимы KEY_MODE: 0=off 1=iambicA 2=iambicB 3=straight 4=bug  
//                  5=ultimatic 6=plain (non-squeeze, приоритет последней педали)  
// ============================================================================  
  
#include <Arduino.h>  
  
void    keyer_init(void);        // настройка пинов по hw_cfg, вызов из setup()  
void    keyer_poll(void);        // опрос из loop(), внутри шаг 1 мс  
  
void    keyer_set_mode(uint8_t m);   // KEYMODE — runtime-override  
void    keyer_set_wpm(uint8_t wpm);  // KEYWPM 5..60  
uint8_t keyer_mode(void);  
uint8_t keyer_wpm(void);  
  
bool    keyer_paddle(void);      // педаль/ключ нажат (для телеметрии key=)    
bool    keyer_tx(void);          // кейер владеет трактом (key_tx=)    
void    keyer_note_cw_freq(uint32_t hz);  // запомнить частоту CW-задачи    

// Режим аппаратного тумблера [PIN_MODE_SW]:
// true  = режим CW-передатчика (LOW на GND): расписание заморожено, ключ активен
// false = режим Маяка (HIGH или пин=-1): при пине>=0 ключ заблокирован
bool     keyer_cw_tx_mode(void);
bool     keyer_locked_by_beacon_mode(void);

// Рабочая частота ключа + валкодер: перестройка «на лету»
uint32_t keyer_get_freq_hz(void);
void     keyer_set_freq_hz(uint32_t hz);
uint16_t keyer_tone_hz(void);
void     keyer_set_tone_hz(uint16_t hz);

// Две строки статуса для OLED (128x32) в режиме CW-передатчика
void     keyer_status_lines(char* line0, size_t len0, char* line1, size_t len1);

