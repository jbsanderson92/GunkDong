/*
 * GunkDong(TM) v2.1.0 - Dual TLIN1027DRQ1 K-Line Engine (OBD Pin 7 & Saab Pin 8)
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

uint8_t          s_active_pin      = 0;        // 0 = Off/Sleep, 7 = Pin 7 (K1), 8 = Pin 8 (K2)
uint32_t         s_baud            = 10400UL;
KlineJ2534Params s_cfg             = {};
uint32_t         s_last_rx_end_ms  = 0;
bool             s_echo_strip      = true;
bool             s_uart_open       = false;
bool             s_session_open    = false;

bool             s_k1_present      = false;
bool             s_k2_present      = false;
volatile uint32_t s_kline_rx_cnt   = 0UL;
volatile uint32_t s_kline_tx_cnt   = 0UL;

// Non-blocking P1_MAX inter-byte RX frame accumulator (for J2534 async RX streaming & KW82 early frames)
uint8_t          s_acc_buf[300];
size_t           s_acc_len         = 0;
uint32_t         s_acc_start_us    = 0;
int64_t          s_acc_last_rx_us  = 0;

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

void note_pin_populated(uint8_t obd_pin) {
  if (obd_pin == 7U) s_k1_present = true;
  if (obd_pin == 8U) s_k2_present = true;
}

void precision_wait_us(uint32_t duration_us) {
  if (duration_us == 0UL) return;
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

void open_uart_for_pin(uint8_t obd_pin, uint32_t baud, bool drain_rx = true) {
  const int rx_gpio = rx_gpio_for_pin(obd_pin);
  if (rx_gpio < 0) return;
  if (s_uart_open) {
    Serial1.end();
    s_uart_open = false;
  }
  Serial1.setRxBufferSize(1024);
  Serial1.begin(baud, SERIAL_8N1, (int8_t)rx_gpio, (int8_t)PIN_KLINE_TX);
  Serial1.enableRxInternalPull(true);
  if (drain_rx) {
    while (Serial1.available() > 0) {
      Serial1.read();
    }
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
    delayMicroseconds(60);
  }
  return false;
}

uint8_t encode_5baud_addr(uint8_t addr_in, uint8_t parity_mode) {
  if (parity_mode == 0U && (addr_in & 0x80U) != 0U) {
    return addr_in; // Caller explicitly supplied 8-bit wire byte with parity bit 7
  }
  const uint8_t a = (uint8_t)(addr_in & 0x7FU);
  uint8_t ones = 0;
  for (uint8_t b = 0; b < 7U; ++b) {
    if (a & (1U << b)) ones++;
  }
  if (parity_mode == 2U) {
    // Even parity across b0..b7
    const uint8_t pbit = ((ones & 1U) != 0U) ? 0x80U : 0x00U;
    return (uint8_t)(a | pbit);
  }
  // Default ISO 9141-2 / ISO 14230-4 / GM KW82 7O1: odd parity across b0..b7
  const uint8_t pbit = ((ones & 1U) == 0U) ? 0x80U : 0x00U;
  return (uint8_t)(a | pbit);
}

uint32_t snap_kline_baud(uint32_t raw_baud) {
  static const uint32_t kStdRates[] = {
    1200UL, 2400UL, 4800UL, 8192UL, 9600UL, 10400UL,
    19200UL, 38400UL, 57600UL, 115200UL
  };
  uint32_t best_rate = raw_baud;
  uint32_t best_diff = 0xFFFFFFFFUL;
  for (size_t i = 0; i < (sizeof(kStdRates) / sizeof(kStdRates[0])); ++i) {
    const uint32_t std_r = kStdRates[i];
    const uint32_t diff  = (raw_baud > std_r) ? (raw_baud - std_r) : (std_r - raw_baud);
    // Snap if within +/- 4.8% (8192 vs 9600 is 17.2% apart; 9600 vs 10400 is 8.3% apart -> zero overlap)
    if (diff * 1000UL <= std_r * 48UL && diff < best_diff) {
      best_diff = diff;
      best_rate = std_r;
    }
  }
  return best_rate;
}

} // namespace

void gunkdong_kline_reset_j2534_params() {
  s_cfg.p1_min_ms     = 0U;
  s_cfg.p1_max_ms     = 20U;
  s_cfg.p2_min_ms     = 25U;
  s_cfg.p2_max_ms     = 50U;
  s_cfg.p3_min_ms     = 55U;
  s_cfg.p3_max_ms     = 5000U;
  s_cfg.p4_min_us     = 5000U;
  s_cfg.p4_max_us     = 20000U;
  s_cfg.w0_ms         = 300U;
  s_cfg.w1_ms         = 300U;
  s_cfg.w2_ms         = 20U;
  s_cfg.w3_ms         = 20U;
  s_cfg.w4_ms         = 30U;
  s_cfg.w5_ms         = 300U;
  s_cfg.tidle_ms      = 300U;
  s_cfg.tinil_ms      = 25U;
  s_cfg.twup_ms       = 50U;
  s_cfg.parity        = 0U;
  s_cfg.data_bits     = 8U;
  s_cfg.five_baud_mod = 0U;
}

void gunkdong_kline_get_j2534_params(KlineJ2534Params &out_p) {
  out_p = s_cfg;
}

void gunkdong_kline_set_j2534_params(const KlineJ2534Params &p) {
  s_cfg = p;
  if (s_cfg.p1_max_ms == 0U) s_cfg.p1_max_ms = 20U;
  if (s_cfg.tinil_ms == 0U)  s_cfg.tinil_ms  = 25U;
  if (s_cfg.twup_ms <= s_cfg.tinil_ms) s_cfg.twup_ms = (uint16_t)(s_cfg.tinil_ms + 25U);
}

void gunkdong_kline_boot_init() {
  gunkdong_kline_reset_j2534_params();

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
  s_acc_len = 0;
}

bool gunkdong_kline_probe_pin(uint8_t obd_pin) {
  if (obd_pin != 7U && obd_pin != 8U) {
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

  // Mutual exclusion + recessive TXD before waking TLIN1027DRQ1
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
  if (detected) {
    note_pin_populated(obd_pin);
  }

  // Restore previous state cleanly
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
  if (obd_pin == 7U) {
    if (!s_k1_present && reprobe) return gunkdong_kline_probe_pin(7U);
    return s_k1_present;
  }
  if (obd_pin == 8U) {
    if (!s_k2_present && reprobe) return gunkdong_kline_probe_pin(8U);
    return s_k2_present;
  }
  return false;
}

void gunkdong_kline_clear_rx() {
  s_acc_len = 0;
  if (s_uart_open) {
    while (Serial1.available() > 0) {
      Serial1.read();
    }
  }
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
  s_acc_len = 0;
}

KlineStatus gunkdong_kline_select_pin(uint8_t obd_pin,
                                      uint32_t baud,
                                      uint16_t p4_us,
                                      bool echo_strip,
                                      bool allow_dual,
                                      bool require_probe) {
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
  s_cfg.p4_min_us = p4_us;
  s_echo_strip = echo_strip;
  s_acc_len = 0;

  if (require_probe && !gunkdong_kline_probe_pin(obd_pin)) {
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
  if (p1_max_ms > 0) s_cfg.p1_max_ms = p1_max_ms;
  if (p2_max_ms > 0) s_cfg.p2_max_ms = p2_max_ms;
  s_cfg.p3_min_ms = p3_min_ms;
  s_cfg.p4_min_us = p4_min_us;
}

void gunkdong_kline_get_timing(uint16_t &p1_max_ms, uint16_t &p2_max_ms,
                               uint16_t &p3_min_ms, uint16_t &p4_min_us) {
  p1_max_ms = s_cfg.p1_max_ms;
  p2_max_ms = s_cfg.p2_max_ms;
  p3_min_ms = s_cfg.p3_min_ms;
  p4_min_us = s_cfg.p4_min_us;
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
  if (baud == 0UL) baud = 10400UL;
  s_baud = baud;
  res.detected_baud = baud;
  s_acc_len = 0;

  // Pre-drive TXD HIGH and enable ONLY the requested TLIN1027DRQ1 (never pulse L-line on other pin!)
  detach_uart_hold_tx_high();
  digitalWrite(PIN_KLINE7_EN, (obd_pin == 7U) ? HIGH : LOW);
  digitalWrite(PIN_KLINE8_EN, (obd_pin == 8U) ? HIGH : LOW);
  const int rx_gpio = rx_gpio_for_pin(obd_pin);
  pinMode(rx_gpio, INPUT_PULLUP);
  delayMicroseconds(150);

  // Honor configured J2534 TIDLE (Tech2Win sets TIDLE = 1 ms or 0 ms so StartComm fits ISO_P2MAX!)
  if (s_cfg.tidle_ms > 0U) {
    precision_wait_us((uint32_t)s_cfg.tidle_ms * 1000UL);
  }

  const int64_t tinil_us = (int64_t)((s_cfg.tinil_ms > 0U) ? s_cfg.tinil_ms : 25U) * 1000LL;
  const uint16_t tinh_ms = (s_cfg.twup_ms > s_cfg.tinil_ms)
                               ? (uint16_t)(s_cfg.twup_ms - s_cfg.tinil_ms)
                               : 25U;
  const int64_t tinh_us  = (int64_t)tinh_ms * 1000LL;

  // Drive GPIO16 LOW for TINIL (25.0 ms) and sample TLIN1027 single-wire echo mid-pulse
  gunkdong_led_pulse_kline();
  const int64_t t0 = esp_timer_get_time();
  digitalWrite(PIN_KLINE_TX, LOW);
  while ((esp_timer_get_time() - t0) < (tinil_us / 2)) {}
  const int dom_echo = digitalRead(rx_gpio);
  while ((esp_timer_get_time() - t0) < tinil_us) {}

  // Drive GPIO16 HIGH for TWUP - TINIL (25.0 ms)
  const int64_t t1 = esp_timer_get_time();
  digitalWrite(PIN_KLINE_TX, HIGH);
  delayMicroseconds(80);
  const int rec_echo = digitalRead(rx_gpio);

  if (dom_echo != LOW || rec_echo != HIGH) {
    // TLIN1027 transceiver not populated or +12V VSUP absent -> fail fast cleanly!
    digitalWrite(PIN_KLINE7_EN, LOW);
    digitalWrite(PIN_KLINE8_EN, LOW);
    s_active_pin = 0;
    s_session_open = false;
    res.status = KLINE_ERR_UNPOPULATED;
    return res;
  }
  note_pin_populated(obd_pin);
  s_active_pin = obd_pin;

  // Switch UART1 to 10400 8N1 before T_iniH expires so UART is armed at exact t = TWUP
  open_uart_for_pin(obd_pin, s_baud, true);
  while ((esp_timer_get_time() - t1) < tinh_us) {}
  while (Serial1.available() > 0) {
    Serial1.read();
  }
  s_last_rx_end_ms = 0;

  // Transmit full StartComm payload and read complete ECU response frame
  if (start_req != nullptr && start_req_len > 0) {
    size_t sent_n = 0;
    const KlineStatus tx_st = gunkdong_kline_tx_bytes_checked(start_req, start_req_len, &sent_n);
    if (tx_st != KLINE_OK || sent_n != start_req_len) {
      gunkdong_kline_close();
      res.status = (tx_st == KLINE_ERR_UNPOPULATED) ? KLINE_ERR_UNPOPULATED : KLINE_ERR_INIT_TIMEOUT;
      return res;
    }

    const uint32_t wait_p2 = (s_cfg.p2_max_ms >= 150U) ? (uint32_t)s_cfg.p2_max_ms : 200UL;
    const uint32_t wait_p1 = (s_cfg.p1_max_ms > 0U) ? (uint32_t)s_cfg.p1_max_ms : 20UL;
    res.rx_len = (uint8_t)gunkdong_kline_rx_read(res.rx_buf, sizeof(res.rx_buf), wait_p2, wait_p1);
    if (res.rx_len == 0) {
      res.status = KLINE_ERR_INIT_TIMEOUT;
      return res;
    }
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
  if (baud == 0UL) baud = 10400UL;
  s_baud = baud;
  res.detected_baud = baud;
  s_acc_len = 0;

  // Sub-bit 70 us TX->RX echo probe first: fails fast (<1 ms) if TLIN1027 is unpopulated!
  if (!gunkdong_kline_probe_pin(obd_pin)) {
    gunkdong_kline_close();
    res.status = KLINE_ERR_UNPOPULATED;
    return res;
  }

  detach_uart_hold_tx_high();
  digitalWrite(PIN_KLINE7_EN, (obd_pin == 7U) ? HIGH : LOW);
  digitalWrite(PIN_KLINE8_EN, (obd_pin == 8U) ? HIGH : LOW);
  const int rx_gpio = rx_gpio_for_pin(obd_pin);
  pinMode(rx_gpio, INPUT_PULLUP);
  s_active_pin = obd_pin;

  // W0 bus idle HIGH before 5-baud start bit (default 300 ms)
  const uint32_t w0_wait_ms = (s_cfg.w0_ms > 0U) ? (uint32_t)s_cfg.w0_ms : 300UL;
  precision_wait_us(w0_wait_ms * 1000UL);

  const uint8_t wire_byte = encode_5baud_addr(addr_7bit, s_cfg.parity);
  gunkdong_led_pulse_kline();

  // 5-baud bit-bang on GPIO16: 200.0 ms/bit (1 Start=0, 8 Data LSB-first, 1 Stop=1)
  int64_t bit_edge = esp_timer_get_time();

  // Start bit (LOW) — verify dominant echo mid-bit as secondary hardware check
  digitalWrite(PIN_KLINE_TX, LOW);
  precision_wait_us(100000UL);
  const int start_dom_echo = digitalRead(rx_gpio);
  bit_edge += 200000LL;
  while (esp_timer_get_time() < bit_edge) { delay(1); }

  if (start_dom_echo != LOW) {
    gunkdong_kline_close();
    res.status = KLINE_ERR_UNPOPULATED;
    return res;
  }

  // 8 data/parity bits LSB-first
  for (uint8_t b = 0; b < 8U; ++b) {
    digitalWrite(PIN_KLINE_TX, ((wire_byte >> b) & 1U) ? HIGH : LOW);
    gunkdong_led_pulse_kline();
    bit_edge += 200000LL;
    while (esp_timer_get_time() < bit_edge) { delay(1); }
  }

  // Stop bit (HIGH, 200.0 ms): pre-arm UART1 right at the start of the Stop bit so UART1 driver
  // is ready well before the Stop bit ends and updateBaudRate() takes <5 us during 0x55 Stop bit!
  digitalWrite(PIN_KLINE_TX, HIGH);
  open_uart_for_pin(obd_pin, s_baud, true);
  bit_edge += 200000LL;
  while (esp_timer_get_time() < bit_edge) { delay(1); }
  while (Serial1.available() > 0) {
    Serial1.read();
  }

  // Measure ECU 0x55 sync byte pulse widths (9 alternating bit intervals: Start=0,1,0,1,0,1,0,1,0 -> Stop=1)
  const uint32_t w1_timeout_ms = (s_cfg.w1_ms >= 300U) ? (uint32_t)s_cfg.w1_ms : 550UL;
  const int64_t w1_deadline_us = esp_timer_get_time() + (int64_t)w1_timeout_ms * 1000LL;

  while (gpio_get_level((gpio_num_t)rx_gpio) != 0) {
    if (esp_timer_get_time() >= w1_deadline_us) {
      gunkdong_kline_close();
      res.status = KLINE_ERR_INIT_TIMEOUT;
      return res;
    }
  }

  int64_t t_edges[10];
  t_edges[0] = esp_timer_get_time();
  bool edges_ok = true;
  for (uint8_t e = 1U; e <= 9U; ++e) {
    const int want_lvl = (e & 1U) ? 1 : 0;
    const int64_t bit_dl = t_edges[e - 1U] + 2500LL; // Covers down to <500 baud
    while (gpio_get_level((gpio_num_t)rx_gpio) != want_lvl) {
      if (esp_timer_get_time() >= bit_dl) {
        edges_ok = false;
        break;
      }
    }
    if (!edges_ok) break;
    t_edges[e] = esp_timer_get_time();
  }

  if (!edges_ok) {
    gunkdong_kline_close();
    res.status = KLINE_ERR_INIT_TIMEOUT;
    return res;
  }

  const int64_t total_9bits_us = t_edges[9] - t_edges[0];
  const int64_t avg_bit_us = total_9bits_us / 9LL;
  bool sync_pattern_valid = (avg_bit_us >= 8LL && avg_bit_us <= 1200LL);
  for (uint8_t e = 1U; sync_pattern_valid && e <= 9U; ++e) {
    const int64_t dt = t_edges[e] - t_edges[e - 1U];
    if (dt < (avg_bit_us / 2LL) || dt > (avg_bit_us * 2LL)) {
      sync_pattern_valid = false;
    }
  }
  if (!sync_pattern_valid) {
    gunkdong_kline_close();
    res.status = KLINE_ERR_HANDSHAKE;
    return res;
  }

  const uint32_t raw_baud = (uint32_t)((9000000ULL + (uint64_t)(total_9bits_us / 2LL)) / (uint64_t)total_9bits_us);
  const uint32_t snapped_baud = snap_kline_baud(raw_baud);
  if (snapped_baud >= 1200UL && snapped_baud <= 250000UL) {
    if (snapped_baud != s_baud) {
      Serial1.updateBaudRate(snapped_baud);
      s_baud = snapped_baud;
    }
    res.detected_baud = s_baud;
  }

  // Wait half a bit into 0x55's Stop bit and discard ONLY the 0x55 byte shifted in by UART1
  const int64_t drain_until = t_edges[9] + (avg_bit_us / 2LL) + 12LL;
  while (esp_timer_get_time() < drain_until) {}
  while (Serial1.available() > 0) {
    Serial1.read();
  }

  // Read KB1 & KB2 at the auto-detected baud rate (e.g. 8192 for Saab SRS KW82!)
  const uint32_t w2_timeout_ms = (s_cfg.w2_ms >= 50U) ? (uint32_t)s_cfg.w2_ms : 120UL;
  const uint32_t w3_timeout_ms = (s_cfg.w3_ms >= 50U) ? (uint32_t)s_cfg.w3_ms : 120UL;
  if (!wait_rx_byte(res.kw1, w2_timeout_ms) || !wait_rx_byte(res.kw2, w3_timeout_ms)) {
    gunkdong_kline_close();
    res.status = KLINE_ERR_HANDSHAKE;
    return res;
  }

  res.rx_buf[0] = 0x55U;
  res.rx_buf[1] = res.kw1;
  res.rx_buf[2] = res.kw2;
  res.rx_len    = 3U;

  if (s_cfg.five_baud_mod != 3U) {
    // Wait W4 (default 25..30 ms) then transmit ~KB2 (or ~addr if mode 2)
    uint32_t w4_delay_ms = (s_cfg.w4_ms > 0U) ? (uint32_t)s_cfg.w4_ms : 25UL;
    if (w4_delay_ms > 100UL) w4_delay_ms = 30UL;
    precision_wait_us(w4_delay_ms * 1000UL);

    const uint8_t hs_tx = (s_cfg.five_baud_mod == 2U) ? (uint8_t)(~wire_byte) : (uint8_t)(~res.kw2);
    Serial1.write(hs_tx);
    Serial1.flush(true);

    // Strip & verify the 1-byte local TLIN1027 echo of ~KB2 without touching any subsequent ECU byte!
    uint8_t hs_echo = 0;
    if (!wait_rx_byte(hs_echo, 20U)) {
      gunkdong_kline_close();
      res.status = KLINE_ERR_UNPOPULATED;
      return res;
    }

    const bool is_kw82_or_kw81 = (s_cfg.five_baud_mod == 1U) ||
                                 ((res.kw2 & 0x7FU) == 0x02U) ||
                                 ((res.kw2 & 0x7FU) == 0x01U) ||
                                 (s_baud == 8192UL) ||
                                 (s_baud == 9600UL);
    if (!is_kw82_or_kw81 && s_cfg.five_baud_mod == 0U) {
      // FIVE_BAUD_MOD == 0 (KW2000 / KW08 / ISO 9141-2): wait W4 for ~addr from ECU
      const uint32_t w4_rx_ms = (s_cfg.w4_ms >= 50U) ? ((uint32_t)s_cfg.w4_ms * 2UL) : 150UL;
      uint8_t inv_addr = 0;
      if (!wait_rx_byte(inv_addr, w4_rx_ms)) {
        gunkdong_kline_close();
        res.status = KLINE_ERR_HANDSHAKE;
        return res;
      }
      res.rx_buf[3] = inv_addr;
      res.rx_len    = 4U;
    }
    // FIVE_BAUD_MOD == 1 (Saab SRS KW82 / KW81): ECU does NOT send ~addr!
    // Leave Serial1 RX continuously buffering immediately after ~KB2 so early ECU frames
    // arriving before Tech2Win starts its RX CoP are preserved for PassThruReadMsgs!
  }

  s_last_rx_end_ms = millis();
  s_session_open = true;
  res.status = KLINE_OK;
  return res;
}

KlineStatus gunkdong_kline_tx_bytes_checked(const uint8_t *data, size_t len, size_t *out_sent) {
  if (out_sent) *out_sent = 0;
  if (data == nullptr || len == 0 || !s_uart_open || s_active_pin == 0) {
    return KLINE_ERR_BAD_PIN;
  }

  // Honor ISO 9141-2 / ISO 14230-2 P3_min delay after prior ECU response
  if (s_last_rx_end_ms != 0 && s_cfg.p3_min_ms > 0) {
    const uint32_t elapsed = (uint32_t)(millis() - s_last_rx_end_ms);
    if (elapsed < s_cfg.p3_min_ms) {
      precision_wait_us((uint32_t)(s_cfg.p3_min_ms - elapsed) * 1000UL);
    }
  }

  gunkdong_led_pulse_kline();
  size_t sent = 0;
  for (size_t i = 0; i < len; ++i) {
    Serial1.write(data[i]);
    Serial1.flush(true);

    if (s_echo_strip) {
      uint8_t echoed = 0;
      // At >=1200 baud, 10 bits = <=8.4 ms; 18 ms timeout reliably catches missing TLIN1027 hardware
      if (!wait_rx_byte(echoed, 18U)) {
        if (out_sent) *out_sent = sent;
        return KLINE_ERR_UNPOPULATED;
      }
      note_pin_populated(s_active_pin);
    }

    sent++;
    if (i + 1 < len && s_cfg.p4_min_us > 0) {
      precision_wait_us(s_cfg.p4_min_us);
    }
  }
  if (sent > 0U) {
    __atomic_fetch_add(&s_kline_tx_cnt, 1UL, __ATOMIC_RELAXED);
  }
  if (out_sent) *out_sent = sent;
  return KLINE_OK;
}

size_t gunkdong_kline_tx_bytes(const uint8_t *data, size_t len) {
  size_t sent = 0;
  (void)gunkdong_kline_tx_bytes_checked(data, len, &sent);
  return sent;
}

size_t gunkdong_kline_rx_read(uint8_t *out_buf, size_t max_len,
                              uint32_t wait_first_ms, uint32_t inter_byte_ms) {
  if (out_buf == nullptr || max_len == 0 || !s_uart_open || s_active_pin == 0) {
    return 0;
  }

  size_t count = 0;
  uint8_t b = 0;

  if (s_acc_len > 0) {
    const size_t n_copy = (s_acc_len <= max_len) ? s_acc_len : max_len;
    memcpy(out_buf, s_acc_buf, n_copy);
    count = n_copy;
    s_acc_len = 0;
  } else if (wait_first_ms > 0) {
    if (!wait_rx_byte(b, wait_first_ms)) {
      return 0;
    }
    out_buf[count++] = b;
    gunkdong_led_pulse_rx();
  } else {
    while (count < max_len && Serial1.available() > 0) {
      out_buf[count++] = (uint8_t)Serial1.read();
    }
    if (count > 0) {
      __atomic_fetch_add(&s_kline_rx_cnt, 1UL, __ATOMIC_RELAXED);
      gunkdong_led_pulse_rx();
    }
    return count;
  }

  const uint32_t p1_gap = (inter_byte_ms != 25U) ? inter_byte_ms : (uint32_t)s_cfg.p1_max_ms;
  while (count < max_len) {
    if (!wait_rx_byte(b, p1_gap)) {
      break;
    }
    out_buf[count++] = b;
  }
  if (count > 0) {
    __atomic_fetch_add(&s_kline_rx_cnt, 1UL, __ATOMIC_RELAXED);
    s_last_rx_end_ms = millis();
  }
  return count;
}

size_t gunkdong_kline_poll_frame(uint8_t *out_buf, size_t max_len, uint32_t *out_start_us) {
  if (out_buf == nullptr || max_len == 0 || !s_uart_open || s_active_pin == 0) {
    return 0;
  }

  while (Serial1.available() > 0 && s_acc_len < sizeof(s_acc_buf)) {
    const int64_t now_us = esp_timer_get_time();
    if (s_acc_len == 0U) {
      s_acc_start_us = (uint32_t)now_us;
    }
    s_acc_buf[s_acc_len++] = (uint8_t)Serial1.read();
    s_acc_last_rx_us = now_us;
  }

  if (s_acc_len == 0U) {
    return 0;
  }

  const int64_t p1_gap_us = (int64_t)((s_cfg.p1_max_ms >= 5U) ? s_cfg.p1_max_ms : 15U) * 1000LL;
  const int64_t now_us = esp_timer_get_time();
  if ((now_us - s_acc_last_rx_us) >= p1_gap_us || s_acc_len >= sizeof(s_acc_buf) || s_acc_len >= max_len) {
    const size_t n = (s_acc_len <= max_len) ? s_acc_len : max_len;
    memcpy(out_buf, s_acc_buf, n);
    if (out_start_us) *out_start_us = s_acc_start_us;
    if (n < s_acc_len) {
      memmove(s_acc_buf, &s_acc_buf[n], s_acc_len - n);
      s_acc_len -= n;
      s_acc_start_us = (uint32_t)now_us;
    } else {
      s_acc_len = 0U;
    }
    s_last_rx_end_ms = millis();
    __atomic_fetch_add(&s_kline_rx_cnt, 1UL, __ATOMIC_RELAXED);
    gunkdong_led_pulse_rx();
    return n;
  }
  return 0;
}

int gunkdong_kline_available() {
  if (!s_uart_open || s_active_pin == 0) {
    return (int)s_acc_len;
  }
  return (int)s_acc_len + Serial1.available();
}

uint32_t gunkdong_kline_get_rx_count() {
  return __atomic_load_n(&s_kline_rx_cnt, __ATOMIC_RELAXED);
}

uint32_t gunkdong_kline_get_tx_count() {
  return __atomic_load_n(&s_kline_tx_cnt, __ATOMIC_RELAXED);
}

void gunkdong_kline_reset_counters() {
  __atomic_store_n(&s_kline_rx_cnt, 0UL, __ATOMIC_RELAXED);
  __atomic_store_n(&s_kline_tx_cnt, 0UL, __ATOMIC_RELAXED);
}
