/*
 * GunkDong(TM) v1.0 - Optional Dual TLIN1027DRQ1 K-Line Engine (OBD Pin 7 & Pin 8)
 * Copyright (c) 2026 John Benjamin Sanderson / Sanderson Tech LLC.
 * SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
 */
#include "gunkdong_kline.h"
#include "gunkdong_pins.h"
#include "gunkdong_led.h"
#include "esp_timer.h"
#include "driver/gpio.h"
#include <string.h>

namespace {

uint8_t  s_active_pin   = 0;        // 0 = Off/Sleep, 7 = Pin 7, 8 = Pin 8
uint32_t s_baud         = 10400UL;
uint16_t s_p1_max_ms    = 20U;      // Default 20 ms P1 inter-byte ECU RX max
uint16_t s_p2_max_ms    = 50U;      // Default 50 ms P2 request -> response max
uint16_t s_p3_min_ms    = 55U;      // Default 55 ms P3 response -> next request min
uint16_t s_p4_us        = 5000U;    // Default 5.0 ms P4 inter-byte TX spacing
uint32_t s_last_rx_end_ms = 0;
bool     s_echo_strip   = true;
bool     s_uart_open    = false;
bool     s_session_open = false;

bool     s_k1_present   = false;
bool     s_k2_present   = false;

int rx_gpio_for_pin(uint8_t obd_pin) {
  if (obd_pin == 7U) return PIN_KLINE7_RX;
  if (obd_pin == 8U) return PIN_KLINE8_RX;
  return -1;
}

int en_gpio_for_pin(uint8_t obd_pin) {
  if (obd_pin == 7U) return PIN_KLINE7_EN;
  if (obd_pin == 8U) return PIN_KLINE8_EN;
  return -1;
}

void precision_wait_us(uint32_t duration_us) {
  const int64_t start = esp_timer_get_time();
  const int64_t target = start + (int64_t)duration_us;
  while (esp_timer_get_time() < target) {
    if ((target - esp_timer_get_time()) > 2500) {
      delay(1);
    }
  }
}

void detach_uart_hold_tx_high() {
  if (s_uart_open) {
    Serial1.flush(true);
    Serial1.end();
    s_uart_open = false;
  }
  digitalWrite(PIN_KLINE_TX, HIGH);
  pinMode(PIN_KLINE_TX, OUTPUT);
  digitalWrite(PIN_KLINE_TX, HIGH);
}

void open_uart_for_pin(uint8_t obd_pin, uint32_t baud) {
  const int rx_gpio = rx_gpio_for_pin(obd_pin);
  if (rx_gpio < 0) return;
  if (s_uart_open) {
    Serial1.end();
    s_uart_open = false;
  }
  Serial1.setRxBufferSize(1024);
  Serial1.begin(baud, SERIAL_8N1, (int8_t)rx_gpio, (int8_t)PIN_KLINE_TX);
  Serial1.enableRxInternalPull(true);
  while (Serial1.available() > 0) {
    Serial1.read();
  }
  s_uart_open = true;
}

bool wait_rx_byte(uint8_t &out_b, uint32_t timeout_ms) {
  const int64_t deadline = esp_timer_get_time() + (int64_t)timeout_ms * 1000LL;
  while (esp_timer_get_time() < deadline) {
    if (Serial1.available() > 0) {
      out_b = (uint8_t)Serial1.read();
      return true;
    }
    delayMicroseconds(100);
  }
  return false;
}

uint8_t encode_7o1(uint8_t addr_7bit) {
  const uint8_t a = (uint8_t)(addr_7bit & 0x7FU);
  uint8_t ones = 0;
  for (uint8_t b = 0; b < 7U; ++b) {
    if (a & (1U << b)) ones++;
  }
  // Odd parity: total number of 1 bits across b0..b7 must be odd
  const uint8_t parity_bit = ((ones & 1U) == 0U) ? 0x80U : 0x00U;
  return (uint8_t)(a | parity_bit);
}

} // namespace

void gunkdong_kline_boot_init() {
  pinMode(PIN_KLINE7_EN, OUTPUT);
  digitalWrite(PIN_KLINE7_EN, LOW);
  pinMode(PIN_KLINE8_EN, OUTPUT);
  digitalWrite(PIN_KLINE8_EN, LOW);
  digitalWrite(PIN_KLINE_TX, HIGH);
  pinMode(PIN_KLINE_TX, OUTPUT);
  digitalWrite(PIN_KLINE_TX, HIGH);

  auto latch_pin = [](int rx_pin) -> bool {
    if (rx_pin < 0) return false;
    gpio_reset_pin((gpio_num_t)rx_pin);
    pinMode(rx_pin, INPUT_PULLDOWN);
    delayMicroseconds(5000);
    uint8_t highs = 0;
    for (uint8_t i = 0; i < 16U; ++i) {
      if (digitalRead(rx_pin) == HIGH) highs++;
      delayMicroseconds(100);
    }
    if (highs == 16U) {
      pinMode(rx_pin, INPUT_PULLUP);
      return true;
    }
    pinMode(rx_pin, INPUT_PULLDOWN);
    return false;
  };
  s_k1_present = latch_pin(PIN_KLINE7_RX);
  s_k2_present = latch_pin(PIN_KLINE8_RX);
  // Hold both K-Line RX pins in INPUT_PULLUP while idle so unpowered VBAT=0V transceivers never float/chatter
  pinMode(PIN_KLINE7_RX, INPUT_PULLUP);
#if !KLINE_SHARED_RX_PIN
  pinMode(PIN_KLINE8_RX, INPUT_PULLUP);
#endif
  s_active_pin = 0;
  s_session_open = false;
}

bool gunkdong_kline_probe_pin(uint8_t obd_pin) {
  if (!gunkdong_kline_is_populated(obd_pin, false)) {
    return false;
  }
  const uint8_t prev_pin = s_active_pin;
  const bool was_uart = s_uart_open;

  detach_uart_hold_tx_high();
  pinMode(PIN_KLINE7_RX, INPUT_PULLUP);
#if !KLINE_SHARED_RX_PIN
  pinMode(PIN_KLINE8_RX, INPUT_PULLUP);
#endif

  const int en_gpio = en_gpio_for_pin(obd_pin);
  const int other_en = (obd_pin == 7U) ? PIN_KLINE8_EN : PIN_KLINE7_EN;
  const int rx_gpio = rx_gpio_for_pin(obd_pin);

  // Guarantee mutual exclusion and recessive TXD before waking transceiver
  digitalWrite(other_en, LOW);
  digitalWrite(PIN_KLINE_TX, HIGH);
  digitalWrite(en_gpio, HIGH);
  delayMicroseconds(120); // TLIN1027 t_mode_change wake time (<100 us max)

  const int idle_rx = digitalRead(rx_gpio);

  // Sub-bit 70 us dominant echo test (shorter than 1 bit at 10,400 baud = 96.15 us)
  digitalWrite(PIN_KLINE_TX, LOW);
  delayMicroseconds(70);
  const int dom_rx = digitalRead(rx_gpio);
  digitalWrite(PIN_KLINE_TX, HIGH);
  delayMicroseconds(60);
  const int rec_rx = digitalRead(rx_gpio);

  const bool detected = (idle_rx == HIGH) && (dom_rx == LOW) && (rec_rx == HIGH);

  // Restore previous state cleanly (never overwrite boot-latched s_k1_present / s_k2_present)
  if (prev_pin == 7U || prev_pin == 8U) {
    digitalWrite(PIN_KLINE7_EN, (prev_pin == 7U) ? HIGH : LOW);
    digitalWrite(PIN_KLINE8_EN, (prev_pin == 8U) ? HIGH : LOW);
    if (was_uart) {
      open_uart_for_pin(prev_pin, s_baud);
    }
  } else {
    digitalWrite(PIN_KLINE7_EN, LOW);
    digitalWrite(PIN_KLINE8_EN, LOW);
  }

  return detected;
}

bool gunkdong_kline_is_populated(uint8_t obd_pin, bool reprobe) {
  (void)reprobe;
  if (obd_pin == 7U) return s_k1_present;
  if (obd_pin == 8U) return s_k2_present;
  return false;
}

void gunkdong_kline_close() {
  detach_uart_hold_tx_high();
  digitalWrite(PIN_KLINE7_EN, LOW);
  digitalWrite(PIN_KLINE8_EN, LOW);
  pinMode(PIN_KLINE7_RX, INPUT_PULLUP);
#if !KLINE_SHARED_RX_PIN
  pinMode(PIN_KLINE8_RX, INPUT_PULLUP);
#endif
  s_active_pin = 0;
  s_session_open = false;
}

KlineStatus gunkdong_kline_select_pin(uint8_t obd_pin,
                                      uint32_t baud,
                                      uint16_t p4_us,
                                      bool echo_strip,
                                      bool allow_dual) {
  if (obd_pin == 0U) {
    gunkdong_kline_close();
    return KLINE_OK;
  }
  if (obd_pin != 7U && obd_pin != 8U) {
    return KLINE_ERR_BAD_PIN;
  }

  if (baud < 1200UL || baud > 250000UL) {
    baud = 10400UL;
  }
  s_baud = baud;
  s_p4_us = p4_us;
  s_echo_strip = echo_strip;

  // Probe hardware presence first; if unpopulated, stay asleep & protect CAN
  if (!gunkdong_kline_probe_pin(obd_pin)) {
    gunkdong_kline_close();
    return KLINE_ERR_UNPOPULATED;
  }

  detach_uart_hold_tx_high();
  if (!allow_dual) {
    digitalWrite(PIN_KLINE7_EN, LOW);
    digitalWrite(PIN_KLINE8_EN, LOW);
  }
  digitalWrite(en_gpio_for_pin(obd_pin), HIGH);
  delayMicroseconds(120);

  s_active_pin = obd_pin;
  open_uart_for_pin(obd_pin, s_baud);
  return KLINE_OK;
}

uint8_t gunkdong_kline_get_active_pin() {
  return s_active_pin;
}

uint32_t gunkdong_kline_get_baud() {
  return s_baud;
}

bool gunkdong_kline_is_session_open() {
  return s_session_open;
}

void gunkdong_kline_set_timing(uint16_t p1_max_ms, uint16_t p2_max_ms,
                               uint16_t p3_min_ms, uint16_t p4_min_us) {
  if (p1_max_ms > 0) s_p1_max_ms = p1_max_ms;
  if (p2_max_ms > 0) s_p2_max_ms = p2_max_ms;
  s_p3_min_ms = p3_min_ms;
  s_p4_us = p4_min_us;
}

void gunkdong_kline_get_timing(uint16_t &p1_max_ms, uint16_t &p2_max_ms,
                               uint16_t &p3_min_ms, uint16_t &p4_min_us) {
  p1_max_ms = s_p1_max_ms;
  p2_max_ms = s_p2_max_ms;
  p3_min_ms = s_p3_min_ms;
  p4_min_us = s_p4_us;
}

uint8_t gunkdong_kline_calc_checksum(const uint8_t *data, size_t len) {
  uint8_t sum = 0;
  if (data != nullptr) {
    for (size_t i = 0; i < len; ++i) {
      sum = (uint8_t)(sum + data[i]);
    }
  }
  return sum;
}

KlineInitResult gunkdong_kline_fast_init(uint8_t obd_pin,
                                         uint32_t baud,
                                         const uint8_t *start_req,
                                         uint8_t start_req_len) {
  KlineInitResult res;
  memset(&res, 0, sizeof(res));
  res.obd_pin = obd_pin;

  if (obd_pin != 7U && obd_pin != 8U) {
    res.status = KLINE_ERR_BAD_PIN;
    return res;
  }
  if (!gunkdong_kline_is_populated(obd_pin, false)) {
    res.status = KLINE_ERR_UNPOPULATED;
    return res;
  }
  if (baud == 0) baud = 10400UL;
  s_baud = baud;

  // Pre-drive TXD HIGH and enable only the requested TLIN1027DRQ1
  detach_uart_hold_tx_high();
  digitalWrite(PIN_KLINE7_EN, (obd_pin == 7U) ? HIGH : LOW);
  digitalWrite(PIN_KLINE8_EN, (obd_pin == 8U) ? HIGH : LOW);
  const int rx_gpio = rx_gpio_for_pin(obd_pin);
  pinMode(rx_gpio, INPUT_PULLUP);
  delayMicroseconds(150);

  // ISO 14230-4 W5 bus idle >= 300 ms HIGH
  precision_wait_us(310000UL);

  // T_iniL = 25.0 ms +/- 1 ms dominant LOW (also verifies TLIN1027 local echo mid-pulse!)
  gunkdong_led_pulse_kline();
  const int64_t t0 = esp_timer_get_time();
  digitalWrite(PIN_KLINE_TX, LOW);
  while ((esp_timer_get_time() - t0) < 12500LL) {}
  const int dom_echo = digitalRead(rx_gpio);
  while ((esp_timer_get_time() - t0) < 25000LL) {}

  // T_iniH = 25.0 ms +/- 1 ms recessive HIGH
  const int64_t t1 = esp_timer_get_time();
  digitalWrite(PIN_KLINE_TX, HIGH);

  if (dom_echo != LOW) {
    // +12V VSUP is absent — shut down cleanly without mutating boot-latched hardware presence
    digitalWrite(PIN_KLINE7_EN, LOW);
    digitalWrite(PIN_KLINE8_EN, LOW);
    s_active_pin = 0;
    s_session_open = false;
    res.status = KLINE_ERR_UNPOPULATED;
    return res;
  }

  s_active_pin = obd_pin;

  // Open UART1 right before T_iniH finishes so TX/RX is ready at exact t = 25.0 ms
  open_uart_for_pin(obd_pin, s_baud);
  while ((esp_timer_get_time() - t1) < 25000LL) {}

  // Transmit StartCommunication frame if provided (e.g. C1 33 F1 81 66)
  if (start_req != nullptr && start_req_len > 0) {
    gunkdong_kline_tx_bytes(start_req, start_req_len);
    res.rx_len = (uint8_t)gunkdong_kline_rx_read(res.rx_buf, sizeof(res.rx_buf), 120U, 25U);
    if (res.rx_len == 0) {
      gunkdong_kline_close();
      res.status = KLINE_ERR_INIT_TIMEOUT;
      return res;
    }
    // Extract KW1/KW2 from KWP2000 StartCommunication positive response (0xC1 KW1 KW2)
    for (uint8_t i = 0; i + 2 < res.rx_len; ++i) {
      if (res.rx_buf[i] == 0xC1U && i >= 2) {
        res.kw1 = res.rx_buf[i + 1];
        res.kw2 = res.rx_buf[i + 2];
        break;
      }
    }
  }

  s_session_open = true;
  res.status = KLINE_OK;
  return res;
}

KlineInitResult gunkdong_kline_slow_init_5baud(uint8_t obd_pin,
                                               uint8_t addr_7bit,
                                               uint32_t baud,
                                               bool iso9141_mode) {
  (void)iso9141_mode;
  KlineInitResult res;
  memset(&res, 0, sizeof(res));
  res.obd_pin = obd_pin;

  if (obd_pin != 7U && obd_pin != 8U) {
    res.status = KLINE_ERR_BAD_PIN;
    return res;
  }
  if (!gunkdong_kline_is_populated(obd_pin, false)) {
    res.status = KLINE_ERR_UNPOPULATED;
    return res;
  }
  if (baud == 0) baud = 10400UL;
  s_baud = baud;

  if (!gunkdong_kline_probe_pin(obd_pin)) {
    gunkdong_kline_close();
    res.status = KLINE_ERR_UNPOPULATED;
    return res;
  }

  detach_uart_hold_tx_high();
  digitalWrite(PIN_KLINE7_EN, (obd_pin == 7U) ? HIGH : LOW);
  digitalWrite(PIN_KLINE8_EN, (obd_pin == 8U) ? HIGH : LOW);
  s_active_pin = obd_pin;

  // W0 >= 300 ms idle HIGH before 5-baud start bit
  precision_wait_us(310000UL);

  const uint8_t wire_byte = encode_7o1(addr_7bit);
  gunkdong_led_pulse_kline();

  // 5-baud bit-bang: 200.0 ms (200,000 us) per bit: 1 Start (0), 8 Data+Parity LSB..MSB, 1 Stop (1)
  int64_t bit_edge = esp_timer_get_time();

  // Start bit (LOW)
  digitalWrite(PIN_KLINE_TX, LOW);
  bit_edge += 200000LL;
  while (esp_timer_get_time() < bit_edge) { delay(1); }

  // 7 data bits + 1 odd parity bit
  for (uint8_t b = 0; b < 8U; ++b) {
    digitalWrite(PIN_KLINE_TX, ((wire_byte >> b) & 1U) ? HIGH : LOW);
    gunkdong_led_pulse_kline();
    bit_edge += 200000LL;
    while (esp_timer_get_time() < bit_edge) { delay(1); }
  }

  // Stop bit (HIGH)
  digitalWrite(PIN_KLINE_TX, HIGH);
  open_uart_for_pin(obd_pin, s_baud);
  bit_edge += 200000LL;
  while (esp_timer_get_time() < bit_edge) { delay(1); }

  // Clear any transition glitch during stop bit
  while (Serial1.available() > 0) {
    Serial1.read();
  }

  // Wait W1 (up to 500 ms) for sync byte 0x55
  uint8_t sync_b = 0;
  if (!wait_rx_byte(sync_b, 550U) || sync_b != 0x55U) {
    gunkdong_kline_close();
    res.status = KLINE_ERR_INIT_TIMEOUT;
    return res;
  }

  // Read KW1 and KW2 (W2, W3 <= 20 ms typical, 100 ms max tolerance)
  if (!wait_rx_byte(res.kw1, 100U) || !wait_rx_byte(res.kw2, 100U)) {
    gunkdong_kline_close();
    res.status = KLINE_ERR_HANDSHAKE;
    return res;
  }

  // Wait W4 (30 ms, valid window 25..50 ms) then transmit ~KW2
  precision_wait_us(30000UL);
  const uint8_t inv_kw2 = (uint8_t)(~res.kw2);
  gunkdong_kline_tx_bytes(&inv_kw2, 1U);

  // Wait up to 100 ms for ECU ~addr confirmation (e.g. ~0xB3 = 0x4C / ~0x33 = 0xCC)
  uint8_t inv_addr = 0;
  if (wait_rx_byte(inv_addr, 100U)) {
    res.rx_buf[0] = sync_b;
    res.rx_buf[1] = res.kw1;
    res.rx_buf[2] = res.kw2;
    res.rx_buf[3] = inv_addr;
    res.rx_len = 4U;
  } else {
    res.rx_buf[0] = sync_b;
    res.rx_buf[1] = res.kw1;
    res.rx_buf[2] = res.kw2;
    res.rx_len = 3U;
  }

  // Wait P3 (55 ms) before first diagnostic request
  precision_wait_us(55000UL);
  s_session_open = true;
  res.status = KLINE_OK;
  return res;
}

size_t gunkdong_kline_tx_bytes(const uint8_t *data, size_t len) {
  if (data == nullptr || len == 0 || !s_uart_open || s_active_pin == 0) {
    return 0;
  }

  // Honor ISO 9141-2 / ISO 14230-2 P3_min delay after prior ECU response
  if (s_last_rx_end_ms != 0 && s_p3_min_ms > 0) {
    const uint32_t elapsed = (uint32_t)(millis() - s_last_rx_end_ms);
    if (elapsed < s_p3_min_ms) {
      precision_wait_us((uint32_t)(s_p3_min_ms - elapsed) * 1000UL);
    }
  }

  gunkdong_led_pulse_kline();
  size_t sent = 0;
  for (size_t i = 0; i < len; ++i) {
    Serial1.write(data[i]);
    Serial1.flush(true);

    // Strip single-wire half-duplex local TX echo byte immediately
    if (s_echo_strip) {
      uint8_t echoed = 0;
      (void)wait_rx_byte(echoed, 10U);
    }

    sent++;
    if (i + 1 < len && s_p4_us > 0) {
      precision_wait_us(s_p4_us);
    }
  }
  return sent;
}

size_t gunkdong_kline_rx_read(uint8_t *out_buf, size_t max_len,
                              uint32_t wait_first_ms, uint32_t inter_byte_ms) {
  if (out_buf == nullptr || max_len == 0 || !s_uart_open || s_active_pin == 0) {
    return 0;
  }

  size_t count = 0;
  uint8_t b = 0;

  if (wait_first_ms > 0) {
    if (!wait_rx_byte(b, wait_first_ms)) {
      return 0;
    }
    out_buf[count++] = b;
    gunkdong_led_pulse_kline();
  } else {
    while (count < max_len && Serial1.available() > 0) {
      out_buf[count++] = (uint8_t)Serial1.read();
    }
    if (count > 0) {
      gunkdong_led_pulse_kline();
    }
    return count;
  }

  const uint32_t p1_gap = (inter_byte_ms != 25U) ? inter_byte_ms : (uint32_t)s_p1_max_ms;
  while (count < max_len) {
    if (!wait_rx_byte(b, p1_gap)) {
      break;
    }
    out_buf[count++] = b;
  }
  if (count > 0) {
    s_last_rx_end_ms = millis();
  }
  return count;
}

int gunkdong_kline_available() {
  if (!s_uart_open || s_active_pin == 0) {
    return 0;
  }
  return Serial1.available();
}
