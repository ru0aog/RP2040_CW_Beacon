// ============================================================================
// src/bt/bt_uart.cpp — драйвер Bluetooth UART (JDY-33 SPP/BLE) и роутер консоли
// ============================================================================
#include "bt_uart.h"
#include "../storage/config_parser.h"

Stream* g_cmd_io = &Serial;

static HardwareSerial* s_bt_port = nullptr;
static bool s_bt_ready = false;
static bool s_bt_active = false;

static bool is_uart0_tx(int8_t p) { return p == 0 || p == 12 || p == 16 || p == 28; }
static bool is_uart0_rx(int8_t p) { return p == 1 || p == 13 || p == 17 || p == 29; }
static bool is_uart1_tx(int8_t p) { return p == 4 || p == 8  || p == 20 || p == 24; }
static bool is_uart1_rx(int8_t p) { return p == 5 || p == 9  || p == 21 || p == 25; }

#include <Adafruit_TinyUSB.h>

static bool s_bt_at_ok = false;

static void bt_usb_delay_ms(uint32_t ms) {
  uint32_t t0 = millis();
  while ((uint32_t)(millis() - t0) < ms) {
    TinyUSBDevice.task();
  }
}

static bool probe_at_ok(HardwareSerial* port, uint32_t baud, bool need_end) {
  if (need_end) port->end();
  port->begin(baud);
  bt_usb_delay_ms(30);
  while (port->available()) port->read();
  port->print("AT\r\n");
  port->flush();
  uint32_t t0 = millis();
  char buf[24] = {0};
  uint8_t n = 0;
  while ((uint32_t)(millis() - t0) < 150u && n < sizeof(buf) - 1) {
    TinyUSBDevice.task();
    if (port->available()) {
      buf[n++] = (char)port->read();
      buf[n] = 0;
      if (strstr(buf, "OK") != nullptr) return true;
    }
  }
  return false;
}

void bt_uart_init(void) {
  static bool s_uart0_opened = false;
  static bool s_uart1_opened = false;

  s_bt_ready = false;
  s_bt_at_ok = false;
  s_bt_port = nullptr;
  s_bt_active = false;
  g_cmd_io = &Serial;

  int8_t rx = hw_cfg.pin_bt_rx;
  int8_t tx = hw_cfg.pin_bt_tx;
  if (rx < 0 || tx < 0) return;

  // Защита от конфликта с пинами GPS
  if (hw_cfg.pin_gps_rx >= 0 && (rx == hw_cfg.pin_gps_rx || tx == hw_cfg.pin_gps_rx)) {
    Serial.println(F("[BT] ошибка: пины BT конфликтуют с PIN_GPS_RX"));
    return;
  }

  HardwareSerial* port = nullptr;
  bool* opened_flag = nullptr;
  if (is_uart0_rx(rx) && is_uart0_tx(tx)) {
    if (s_uart0_opened) { Serial1.end(); s_uart0_opened = false; }
    Serial1.setRX((pin_size_t)rx);
    Serial1.setTX((pin_size_t)tx);
    Serial1.setFIFOSize(1024);
    port = &Serial1;
    opened_flag = &s_uart0_opened;
  } else if (is_uart1_rx(rx) && is_uart1_tx(tx)) {
    if (s_uart1_opened) { Serial2.end(); s_uart1_opened = false; }
    Serial2.setRX((pin_size_t)rx);
    Serial2.setTX((pin_size_t)tx);
    Serial2.setFIFOSize(1024);
    port = &Serial2;
    opened_flag = &s_uart1_opened;
  }
  else {
    Serial.printf("[BT] ошибка: пара RX=GP%d TX=GP%d не принадлежит одному аппаратному UART\r\n",
                  (int)rx, (int)tx);
    return;
  }

  uint32_t active_baud = 115200UL;
  if (probe_at_ok(port, 115200UL, false)) {
    s_bt_at_ok = true;
  } else if (probe_at_ok(port, 9600UL, true)) {
    s_bt_at_ok = true;
    port->print("AT+NAME=RP2040-Beacon\r\n");
    port->flush();
    bt_usb_delay_ms(60);
    port->print("AT+NAMB=RP2040-Beacon-BLE\r\n");
    port->flush();
    bt_usb_delay_ms(60);
    port->print("AT+BAUD8\r\n"); // 8 = 115200 бод в JDY-33
    port->flush();
    bt_usb_delay_ms(120);
    // Проверяем, перешёл ли модуль на 115200; если нет — остаёмся на 9600
    if (!probe_at_ok(port, 115200UL, true)) {
      probe_at_ok(port, 9600UL, true);
      active_baud = 9600UL;
    }
  } else {
    port->end();
    port->begin(115200UL);
    bt_usb_delay_ms(20);
  }
  *opened_flag = true;
  while (port->available()) port->read();

  s_bt_port = port;
  s_bt_ready = true;
  Serial.printf("[BT] JDY-33 UART: RX=GP%d TX=GP%d (%lu бод, AT=%s)\r\n",
                (int)rx, (int)tx, (unsigned long)active_baud,
                s_bt_at_ok ? "ОК" : "нет ответа — проверьте TX/RX и +5В");
}

bool bt_uart_ready(void) {
  return s_bt_ready && (s_bt_port != nullptr);
}

Stream* bt_uart_stream(void) {
  return s_bt_ready ? (Stream*)s_bt_port : nullptr;
}

void bt_uart_set_active(bool bt_active) {
  if (bt_active && bt_uart_ready()) {
    s_bt_active = true;
    g_cmd_io = s_bt_port;
  } else {
    s_bt_active = false;
    g_cmd_io = &Serial;
  }
}

bool bt_uart_is_active(void) {
  return s_bt_active && bt_uart_ready();
}

void bt_uart_sleep(bool sleep_en) {
  if (!bt_uart_ready()) return;
  if (sleep_en) {
    s_bt_port->print("AT+SLEEP\r\n");
    s_bt_port->flush();
  } else {
    // Для выхода JDY-33 из сна достаточно подать короткий байт пробуждения
    s_bt_port->write((uint8_t)0xFF);
    s_bt_port->flush();
    delay(30);
    while (s_bt_port->available()) s_bt_port->read();
  }
}

