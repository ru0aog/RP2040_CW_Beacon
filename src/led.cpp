// ============================================================================  
// src/led.cpp — heartbeat на WS2812B (GP16)
// ============================================================================  
  
#include <Arduino.h>  
#include <hardware/gpio.h>  
#include <hardware/timer.h>  
#include <hardware/sync.h>  
#include "led.h"  
#include "beacon_state.h"     // rt.state, rt.is_transmitting  
#include "keyer.h"            // sysmode_aprs_mode()
  
// Как в af_led.cpp: адресные LED на GP16 (Zero) и GP23 (YD-RP2040)  
// драйвятся параллельно одной маской — прошивка работает на обеих платах.  
#define LED_PICO_PIN  25  
static int8_t   s_rgb_pin  = -1;
static uint32_t s_rgb_mask = 0;
  
static bool s_enabled = true;

// TX-индикатор: пин из [PIN_LED]; -1 (255) = отключён.  
// Независим от LED_ENABLE — глушится только своим параметром.
// Пин может совпадать с LED_PICO_PIN — тогда он работает как TX-индикатор
// (heartbeat-мигание GP25 всё равно закомментировано).
static int8_t   s_tx_pin  = -1;
static uint32_t s_tx_mask = 0;
static bool     s_tx_inv  = false;
    
void led_tx_init(int8_t pin, bool invert) {    
  if (s_tx_mask && s_tx_pin != pin && s_tx_pin >= 0) {
    sio_hw->gpio_clr = s_tx_mask;
    gpio_set_dir((uint8_t)s_tx_pin, GPIO_IN);
  }
  s_tx_pin = pin;
  s_tx_inv = invert;
  if (pin < 0 || pin >= 30) { s_tx_pin = -1; s_tx_mask = 0; return; }
  s_tx_mask = (1u << (uint8_t)pin);    
  gpio_init((uint8_t)pin);    
  gpio_set_dir((uint8_t)pin, GPIO_OUT);    
  if (s_tx_inv) sio_hw->gpio_set = s_tx_mask;
  else          sio_hw->gpio_clr = s_tx_mask;    
}    

void led_tx(bool on) {
  if (!s_tx_mask) return;
  bool lvl = s_tx_inv ? !on : on;
  if (lvl) sio_hw->gpio_set = s_tx_mask;
  else     sio_hw->gpio_clr = s_tx_mask;
}

void led_set_enabled(bool on) {      
  s_enabled = on;      
  if (!on) { led_off(); sio_hw->gpio_clr = (1u << LED_PICO_PIN); }
}
bool led_enabled(void) { return s_enabled; }

// Точный формирователь таймингов WS2812B на любую частоту clk_sys (48..400 МГц).
// На Cortex-M0+ одна итерация цикла `subs r0, #1; bne` занимает ровно 3 такта CPU.
#include <hardware/clocks.h>

static inline void __attribute__((always_inline)) ws_delay_loops(uint32_t loops) {
  if (!loops) return;
  __asm__ volatile (
    ".syntax unified \n"
    "1: subs %0, #1  \n"
    "   bne  1b      \n"
    : "+l"(loops)
  );
}

// Линейный формирователь для 48 МГц (20.83 нс/такт) — без ветвлений внутри импульса '0'
static void __time_critical_func(send_byte_48m)(uint8_t v) {
  uint32_t mask = s_rgb_mask;
  for (int i = 7; i >= 0; i--) {
    if ((v >> i) & 1u) {
      sio_hw->gpio_set = mask;
      ws_delay_loops(10u);           // ~750 нс
      sio_hw->gpio_clr = mask;
      ws_delay_loops(5u);            // ~500 нс
    } else {
      sio_hw->gpio_set = mask;
      __asm__ volatile ("nop\n nop\n nop\n nop\n nop\n nop\n"); // ~210 нс (< 400 нс)
      sio_hw->gpio_clr = mask;
      ws_delay_loops(12u);           // ~950 нс
    }
  }
}

static void __time_critical_func(send_byte)(uint8_t v, uint32_t l0h, uint32_t l0l,
                                            uint32_t l1h, uint32_t l1l) {
  uint32_t mask = s_rgb_mask;
  for (int i = 7; i >= 0; i--) {
    if ((v >> i) & 1u) {
      sio_hw->gpio_set = mask;
      ws_delay_loops(l1h);
      sio_hw->gpio_clr = mask;
      ws_delay_loops(l1l);
    } else {
      sio_hw->gpio_set = mask;
      ws_delay_loops(l0h);
      sio_hw->gpio_clr = mask;
      ws_delay_loops(l0l);
    }
  }
}

void __not_in_flash_func(led_set)(uint8_t r, uint8_t g, uint8_t b) {
  if (!s_rgb_mask) return;
  uint32_t clk_mhz = clock_get_hz(clk_sys) / 1000000u;
  if (clk_mhz < 12u) clk_mhz = 12u;

  uint32_t irq = save_and_disable_interrupts();
  if (clk_mhz <= 64u) {
    send_byte_48m(g);                // WS2812B: порядок GRB
    send_byte_48m(r);
    send_byte_48m(b);
  } else {
    uint32_t c0h = (clk_mhz * 320u) / 1000u;
    uint32_t c0l = (clk_mhz * 930u) / 1000u;
    uint32_t c1h = (clk_mhz * 750u) / 1000u;
    uint32_t c1l = (clk_mhz * 500u) / 1000u;
    uint32_t l0h = (c0h > 12u) ? ((c0h - 12u) / 3u) : 1u;
    uint32_t l0l = (c0l > 14u) ? ((c0l - 14u) / 3u) : 1u;
    uint32_t l1h = (c1h > 12u) ? ((c1h - 12u) / 3u) : 1u;
    uint32_t l1l = (c1l > 14u) ? ((c1l - 14u) / 3u) : 1u;
    send_byte(g, l0h, l0l, l1h, l1l);
    send_byte(r, l0h, l0l, l1h, l1l);
    send_byte(b, l0h, l0l, l1h, l1l);
  }
  restore_interrupts(irq);
  uint32_t t0 = timer_hw->timerawl;          // latch >=600 мкс
  while ((uint32_t)(timer_hw->timerawl - t0) < 600u) { }
}
  
void __not_in_flash_func(led_off)(void) { led_set(0, 0, 0); }  
  
void led_init(int8_t pin) {        
  if (s_rgb_mask && s_rgb_pin != pin && s_rgb_pin >= 0) {
    sio_hw->gpio_clr = s_rgb_mask;
    gpio_set_dir((uint8_t)s_rgb_pin, GPIO_IN);
  }
  s_rgb_pin = pin;
  if (pin >= 0 && pin < 30) {
    s_rgb_mask = (1u << (uint8_t)pin);
    gpio_init((uint8_t)pin);
    gpio_set_dir((uint8_t)pin, GPIO_OUT);
    sio_hw->gpio_clr = s_rgb_mask;
    if (s_enabled) led_set(0, 0, 10);
  } else {
    s_rgb_pin = -1;
    s_rgb_mask = 0;
  }
}
  
// ----------------------------------------------------------------------------  
// Heartbeat: огибающая 0..50 по фазе 1 с; цвет — по состоянию маяка.  
// ----------------------------------------------------------------------------  
void led_poll(void) {
  if (!s_enabled || !s_rgb_mask) return;
  
  static uint32_t t0 = 0;  
  static uint8_t last_r = 0xFF, last_g = 0xFF, last_b = 0xFF;  

  // В режиме телеграфного передатчика (ТЛГ) или при работе с ключа RGB полностью отключён,
  // чтобы 650-мкс блокировка прерываний WS2812B не конфликтовала с 1-мс таймером манипуляции
  SysOpMode sm = sysmode_get();
  if (sm == SYS_MODE_CW || keyer_tx()) {
    if (last_r != 0 || last_g != 0 || last_b != 0) {
      led_off();
      last_r = 0; last_g = 0; last_b = 0;
    }
    return;
  }
  
  uint32_t ph = (millis() - t0) % 1000;  
  uint8_t e;   // огибающая яркости  
  
  if (ph < 200)       e = (uint8_t)((ph * 7) / 200);          // набор ~3%  
  else if (ph < 220)  e = 50;                                 // вспышка 20 мс  
  else if (ph < 500)  e = (uint8_t)(50 - ((ph - 220) * 50) / 280); // спад  
  else                e = 0;                                  // тишина  

  uint8_t r, g, b;  
  if (rt.state == ST_TX_ACTIVE || rt.is_transmitting) {  
    if (sm == SYS_MODE_APRS) { r = e; g = 0; b = e; }              // АПРС TX — малиновый
    else                     { r = e; g = 0; b = 0; }              // МАЯК TX — красный
  } else if (rt.state == ST_ERROR_RECOVERY) {  
    r = 0; g = 0; b = e;                                           // ошибка — синий  
  } else if (sm == SYS_MODE_APRS) {  
    r = 0; g = e; b = e;                                           // АПРС ожидание — циановый
  } else {  
    r = 0; g = e; b = 0;                                           // МАЯК ожидание — зелёный  
  }  

  if (r != last_r || g != last_g || b != last_b) {    
    led_set(r, g, b);    
    last_r = r; last_g = g; last_b = b;    
  }    


  // LED-светодиод отключил т.к. мигание давало помеху на излучаемый сигнал, 
  // возможно при разгоне до 400 МГц не хватает энергии питания.
  // С RGB-светодиодом такой проблемы нет
  /*
  // GP25: мигает в такт огибающей — живой loop() виден и на обычной Pico
  static bool last_on = false;
  bool on = (e > 0);
  if (on != last_on) {
    if (on) sio_hw->gpio_set = (1u << LED_PICO_PIN);
    else    sio_hw->gpio_clr = (1u << LED_PICO_PIN);
    last_on = on;
  }
  */

  //sio_hw->gpio_set = (1u << LED_PICO_PIN);

}

