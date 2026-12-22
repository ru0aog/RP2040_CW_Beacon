// ============================================================================  
// src/ui/gui_cmd.h — машинные команды для GUI-панели  
// ============================================================================  
#pragma once  
  
// GTX <мода> <freq_hz> [парам] <текст> — универсальная посылка.  
// Мода: CW|JTTY|RTTY|HELL|WHELL. Парам: WPM для CW, бод[,разнос] для RTTY.  
void gui_cmd_gtx(char* arg);  
// STMON [0|1] — вкл/выкл телеметрию [ST]  
void gui_cmd_stmon(char* arg);
// GREV [0|1] — вкл/выкл глобальное зеркалирование тонов всех многотоновых мод (LSB/USB)
void gui_cmd_grev(char* arg);
// GFREQ [freq_hz] — чтение/сохранение рабочей частоты [FREQ_PANEL] в SET.TXT
void gui_cmd_gfreq(char* arg);

