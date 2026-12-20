// ============================================================================    
// src/ui/gui_status.cpp — репортер [ST] для GUI-панели    
// Формат: [ST] state=<n> mode=<s> freq=<hz> sym=<i>/<n> ch=U+XXXX    
// ============================================================================    
#include "gui_status.h"    
#include "../beacon_state.h"    
#include "../trx/tx_seq.h"    
#include "pico/stdlib.h"    
#include <Arduino.h>    
    
static bool     s_mon   = false;      
static int      s_state = -1;      
static uint16_t s_ch    = 0, s_idx = 0, s_total = 0;      
static uint16_t s_rep_idx = 0xFFFF;   // последний отрепортованный sym-индекс  
static uint32_t s_next_ms = 0;      
    
#define GUI_ST_PERIOD_MS 200   // период репортера при активной TX    
    
void gui_status_init(void) { s_mon = false; s_state = -1; }    
    
void gui_status_set_mon(bool on) { s_mon = on; }    
bool gui_status_mon(void) { return s_mon; }    
    
void gui_status_set_char(uint16_t ch, uint16_t idx, uint16_t total) {    
    s_ch = ch; s_idx = idx; s_total = total;    
}    
    
void gui_status_set_state(int st) {      
    if (st == s_state) return;      
    s_state = st;      
    if (st != ST_TX_ACTIVE) { s_ch = 0; s_idx = 0; s_total = 0; }      
    s_rep_idx = 0xFFFF;               // новая посылка — репортим с нуля  
    if (s_mon)      
        Serial.printf("\n[ST] state=%d\n", st);  
}      
    
void gui_status_poll(void) {        
    if (!s_mon) return;        
  
    // Работа внешним ключом: rt.state остаётся ST_IDLE, но тракт наш.  
    // Репортим фронты захвата/освобождения — панель покажет "KEY".  
    static uint8_t s_key_rep = 0;  
    uint8_t key_tx = (rt.tx_owner == TX_OWNER_KEY);  
    if (key_tx != s_key_rep) {  
        s_key_rep = key_tx;  
        Serial.printf("\n[ST] state=%d mode=KEY\n",  
                      key_tx ? ST_TX_ACTIVE : ST_IDLE);  
    }  
  
    if (s_state != ST_TX_ACTIVE && s_state != ST_TX_PREPARE) return;           
  
    uint32_t now = to_ms_since_boot(get_absolute_time());      
    // Событийный репорт: s_idx сменился — шлём сразу, иначе быстрые  
    // моды (RTTY ~154 мс/код) теряют символы между периодами 200 мс.  
    if (s_idx != s_rep_idx) {  
        s_rep_idx = s_idx;  
        s_next_ms = now + GUI_ST_PERIOD_MS;   // периодический тик отодвигаем  
    } else {  
        if ((int32_t)(now - s_next_ms) < 0) return;      
        s_next_ms = now + GUI_ST_PERIOD_MS;      
    }  
    Serial.printf("\n[ST] state=%d mode=%s freq=%lu sym=%u/%u ch=U+%04X\n",  
                  s_state,      
                  tx_seq_mode_name(),      
                  (unsigned long)tx_seq_freq_hz(),      
                  (unsigned)s_idx, (unsigned)s_total, (unsigned)s_ch);      
}  

