#pragma once  
// ============================================================================  
// src/modes/rsid.h — мода RSID: 16-тоновая MFSK-маркер перед посылкой  
// ============================================================================  
  
#include "mode_iface.h"  
  
// Коды RSID (по таблице fldigi rsid_defs.cxx)    
#define RSID_RTTY_45   39    
#define RSID_RTTY_50   40    
#define RSID_RTTY_75   41    
#define RSID_CW        26    
#define RSID_FELD_HELL 104  
// #define RSID_JTTY   <код> — добавить при наличии в таблице  
  
const Mode* mode_rsid(void);  
  
// Загрузка кода RSID (до start()). false — код вне диапазона.  
bool rsid_load_code(uint16_t code);
