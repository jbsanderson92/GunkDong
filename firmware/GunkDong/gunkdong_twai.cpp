/*
 * GunkDong(TM) v1.0 - Dual On-Chip Hardware TWAI (CAN) + SW-CAN + VBAT Driver
 * Copyright (c) 2026 John Benjamin Sanderson / Sanderson Tech LLC.
 * SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
 */
#include "gunkdong_twai.h"
#include "gunkdong_cobs_proto.h"
#include "gd_blkx_c6.h"
#include "gunkdong_pins.h"
#include "gunkdong_led.h"
#include "esp_attr.h"
#if __has_include("soc/pcr_struct.h")
  #include "soc/pcr_struct.h"
  #define GD_HAS_PCR_STRUCT 1
#else
  #define GD_HAS_PCR_STRUCT 0
#endif
#include "driver/gpio.h"
#include "driver/rtc_io.h"
#include "esp32-hal-adc.h"
#include "esp_timer.h"
#include "soc/twai_struct.h"
#include <Preferences.h>
#include <freertos/FreeRTOS.h>
#include <freertos/semphr.h>
#include <freertos/task.h>
#include <string.h>

namespace {

static constexpr uint16_t RX_RING_SIZE = 512U; // Lock-free SPSC ISR -> Main RX ring
static constexpr uint8_t  TX_POOL_SLOTS         = 48;  // Persistent TX frame descriptors per bus
static constexpr uint32_t TX_QUEUE_DEPTH        = 32;
static constexpr uint32_t VBAT_CAN_FRESH_MAX_MS = 1500UL;

struct TxFrameSlot {
  twai_frame_t      frame;
  uint8_t           data[8];
  volatile bool     in_use;
  volatile bool     done;
  volatile bool     tx_ok;
  volatile uint32_t queued_ms;
};

struct BusContext {
  uint8_t            bus_idx;
  int                tx_pin;
  int                rx_pin;
  twai_node_handle_t handle;
  SemaphoreHandle_t  mtx;
  uint32_t           bitrate;
  bool               enabled;
  bool               listen_only;
  bool               has_filter;
  volatile uint32_t  rx_missed_cnt;
  bool               filter_ext;
  uint32_t           filter_id;
  uint32_t           filter_mask;
  volatile bool      bus_off_latched;
  volatile bool      err_pulse_pending;
  volatile bool      rx_pulse_pending;
  volatile bool      tx_fail_recovery_pending;
  volatile uint32_t  tx_fail_ms;
  uint32_t           last_recover_ms;
  volatile bool      valid_rx_seen;
  uint8_t            tx_alloc_cursor;
  TxFrameSlot        tx_slots[TX_POOL_SLOTS];
};

BusContext s_bus[CAN_BUS_COUNT];
SwcanMode     s_swcan_mode      = SWCAN_MODE_NORMAL_33K;
volatile bool s_host_can_active = false;
portMUX_TYPE  s_ring_mux        = portMUX_INITIALIZER_UNLOCKED;

GunkCanMsg        s_rx_ring[RX_RING_SIZE];
volatile uint16_t s_rx_head = 0;
volatile uint16_t s_rx_tail = 0;
volatile bool     s_rx_overflow = false;
volatile uint32_t s_rx_overflow_cnt = 0;
volatile uint32_t s_twai_err_isr_cnt = 0;

volatile uint16_t s_can_snoop_vbat_mv = 0;
volatile uint32_t s_can_snoop_ms      = 0;
// IRAM-safe cached VBAT in mV updated ONLY in task context (NEVER sample SAR ADC inside ISRs!)
static volatile uint16_t s_vbat_cached_mv   = 0U;
static volatile bool     s_vbat_adc_pop     = false;
static uint32_t          s_vbat_cache_ms    = 0U;
static volatile uint32_t s_can_rx_cnt[CAN_BUS_COUNT] = {0UL, 0UL};
static volatile uint32_t s_can_tx_cnt[CAN_BUS_COUNT] = {0UL, 0UL};
static volatile uint32_t s_hvwu_pulse_cnt  = 0UL;
static volatile bool     s_hil_storm_mode   = false;
static GdTwaiHilVirtualTxHook s_hil_tx_hook = nullptr;

// v2.1.0 Persisted Capless GPIO0 VBAT Calibration (Default: 220k / 15k = 15667 milli-ratio, 0 mV offset)
static constexpr uint32_t kVbatNvsMagic     = 0x47564231UL; // 'GVB1'
static constexpr uint32_t kVbatRatioMin     = 2000UL;
static constexpr uint32_t kVbatRatioMax     = 50000UL;
static constexpr uint16_t kVbatDiodeMaxMv   = 600U;

struct PersistedVbatCalNvs {
  uint32_t magic;
  uint32_t ratio_milli;
  uint16_t diode_offset_mv;
  uint16_t crc16;
};

uint32_t          s_vbat_ratio_milli     = VBAT_DEFAULT_RATIO_MILLI;
uint16_t          s_vbat_diode_offset_mv = VBAT_DEFAULT_DIODE_OFFSET_MV;
adc_attenuation_t s_vbat_applied_atten   = (adc_attenuation_t)0xFF;

adc_attenuation_t pick_vbat_attenuation(uint32_t ratio_milli, uint8_t *out_code = nullptr) {
  if (ratio_milli >= 15000UL) {
    if (out_code != nullptr) *out_code = 0U; // 2.5 dB (0-1300 mV)
    return ADC_2_5db;
  }
  if (ratio_milli >= 10000UL) {
    if (out_code != nullptr) *out_code = 1U; // 6 dB (0-1900 mV)
    return ADC_6db;
  }
  if (out_code != nullptr) *out_code = 2U;   // 11 dB (0-3100 mV)
  return ADC_11db;
}

void apply_vbat_adc_attenuation(bool force_apply = false) {
  const adc_attenuation_t want = pick_vbat_attenuation(s_vbat_ratio_milli, nullptr);
  if (force_apply || s_vbat_applied_atten != want) {
    analogSetAttenuation(want);
    s_vbat_applied_atten = want;
  }
  (void)gpio_pullup_dis((gpio_num_t)PIN_VBAT_ADC);
  (void)rtc_gpio_pullup_dis((gpio_num_t)PIN_VBAT_ADC);
}

void save_vbat_cal_nvs() {
  PersistedVbatCalNvs rec{};
  rec.magic           = kVbatNvsMagic;
  rec.ratio_milli     = s_vbat_ratio_milli;
  rec.diode_offset_mv = s_vbat_diode_offset_mv;
  rec.crc16           = gunkdong_crc16_ccitt(reinterpret_cast<const uint8_t *>(&rec),
                                             offsetof(PersistedVbatCalNvs, crc16));
  Preferences prefs;
  if (prefs.begin("gd_vbat", false)) {
    prefs.putBytes("cal", &rec, sizeof(rec));
    prefs.end();
  }
}

void load_vbat_cal_nvs() {
  s_vbat_ratio_milli     = VBAT_DEFAULT_RATIO_MILLI;
  s_vbat_diode_offset_mv = VBAT_DEFAULT_DIODE_OFFSET_MV;
  Preferences prefs;
  if (prefs.begin("gd_vbat", true)) {
    PersistedVbatCalNvs rec{};
    const size_t got = prefs.getBytes("cal", &rec, sizeof(rec));
    prefs.end();
    if (got == sizeof(rec) && rec.magic == kVbatNvsMagic) {
      const uint16_t crc = gunkdong_crc16_ccitt(reinterpret_cast<const uint8_t *>(&rec),
                                                offsetof(PersistedVbatCalNvs, crc16));
      if (crc == rec.crc16 &&
          rec.ratio_milli >= kVbatRatioMin && rec.ratio_milli <= kVbatRatioMax &&
          rec.diode_offset_mv <= kVbatDiodeMaxMv) {
        s_vbat_ratio_milli     = rec.ratio_milli;
        s_vbat_diode_offset_mv = rec.diode_offset_mv;
      }
    }
  }
}

// Capless GPIO0 multisampler:
//   1. Keeps ADC_ONESHOT attached on GPIO0 (no per-read pinMode teardown) with all internal pull-ups off.
//   2. Brief 30 us internal ~45 kOhm LP_IO/GPIO pull-down impedance check discharges & detects an
//      unpopulated floating GPIO0 pad (collapses to < 45 mV or < 35% of open voltage), whereas any
//      real VBAT divider (220k/15k R_th = 14.0 kOhm .. 100k/22k R_th = 18.0 kOhm) holds >= 60%.
//   3. Releases pull-down + waits 120 us (> 500x RC for 220k/15k) for unloaded high-Z settling.
//   4. 1 dummy analogReadMilliVolts(0) pre-charge read, then 32 rapid reads (~100 us apart),
//      sorted, middle 24 averaged.
uint16_t sample_gpio0_capless_mv() {
  apply_vbat_adc_attenuation(false);

  const gpio_num_t adc_gpio = (gpio_num_t)PIN_VBAT_ADC;
  (void)gpio_pullup_dis(adc_gpio);
  (void)rtc_gpio_pullup_dis(adc_gpio);

  // Ensure ADC_ONESHOT & LP_IO analog mux own GPIO0 before pulsing the LP_IO pull-down
  (void)analogReadMilliVolts(PIN_VBAT_ADC);

  (void)gpio_pulldown_en(adc_gpio);
  (void)rtc_gpio_pulldown_en(adc_gpio);
  delayMicroseconds(35);
  const uint32_t pd_mv = (uint32_t)analogReadMilliVolts(PIN_VBAT_ADC);
  (void)rtc_gpio_pulldown_dis(adc_gpio);
  (void)gpio_pulldown_dis(adc_gpio);
  delayMicroseconds(120);

  (void)analogReadMilliVolts(PIN_VBAT_ADC); // 1 dummy pre-charge read (unloaded high-Z)

  uint16_t samples[32];
  for (uint8_t i = 0; i < 32U; ++i) {
    if (i != 0U) {
      delayMicroseconds(100);
    }
    const uint32_t v = (uint32_t)analogReadMilliVolts(PIN_VBAT_ADC);
    samples[i] = (v > 65535UL) ? 65535U : (uint16_t)v;
  }

  // Insertion sort 32 samples and average the middle 24 (indices 4..27)
  for (uint8_t i = 1U; i < 32U; ++i) {
    const uint16_t key = samples[i];
    int8_t j = (int8_t)i - 1;
    while (j >= 0 && samples[j] > key) {
      samples[j + 1] = samples[j];
      --j;
    }
    samples[j + 1] = key;
  }

  uint32_t sum_mid24 = 0UL;
  for (uint8_t i = 4U; i < 28U; ++i) {
    sum_mid24 += (uint32_t)samples[i];
  }
  const uint16_t adc_mv = (uint16_t)((sum_mid24 + 12UL) / 24UL);

  if (adc_mv < VBAT_ADC_MIN_VALID_MV) {
    return adc_mv;
  }
  // High-impedance floating pad rejection: if internal ~45k pull-down collapsed GPIO0 below
  // 45 mV or below 35% of open-circuit voltage (R_source > 85 kOhm), no VBAT divider is driving it.
  if (pd_mv < 45UL || (pd_mv * 100UL) < ((uint32_t)adc_mv * 35UL)) {
    return (pd_mv < VBAT_ADC_MIN_VALID_MV) ? (uint16_t)pd_mv : 0U;
  }

  // 3.3V VDD-rail saturation check: if the active attenuation clipped at full scale
  // (>= 1380 mV @ 2.5dB, >= 2050 mV @ 6dB, or >= 3200 mV @ 11dB), verify at ADC_11db whether
  // GPIO0 is hard-strapped/pulled to the 3.3V rail (raw >= 4090 / >= 3200 mV => 0 mV unpopulated)
  // vs a legitimate >20V input that merely exceeded the 2.5dB/6dB window.
  const adc_attenuation_t cur_atten = s_vbat_applied_atten;
  const bool clipped = (cur_atten == ADC_2_5db && adc_mv >= 1380U) ||
                       (cur_atten == ADC_6db   && adc_mv >= 2050U) ||
                       (adc_mv >= 3200U);
  if (clipped) {
    if (cur_atten != ADC_11db) {
      analogSetAttenuation(ADC_11db);
      (void)analogReadMilliVolts(PIN_VBAT_ADC);
    }
    const uint16_t raw11 = analogRead(PIN_VBAT_ADC);
    const uint32_t mv11  = (uint32_t)analogReadMilliVolts(PIN_VBAT_ADC);
    if (cur_atten != ADC_11db) {
      analogSetAttenuation(cur_atten);
      (void)analogReadMilliVolts(PIN_VBAT_ADC);
    }
    if (raw11 >= 4090U || mv11 >= 3200UL) {
      return 0U;
    }
    return (mv11 > 65535UL) ? 65535U : (uint16_t)mv11;
  }
  return adc_mv;
}

void IRAM_ATTR rx_ring_push_isr(const GunkCanMsg &m) {
  portENTER_CRITICAL_ISR(&s_ring_mux);
  const uint16_t head = s_rx_head;
  const uint16_t next = (uint16_t)((head + 1U) % RX_RING_SIZE);
  if (next == s_rx_tail) {
    s_rx_overflow = true;
    s_rx_overflow_cnt++;
    portEXIT_CRITICAL_ISR(&s_ring_mux);
    return;
  }
  s_rx_ring[head] = m;
  s_rx_head = next;
  portEXIT_CRITICAL_ISR(&s_ring_mux);
}

bool IRAM_ATTR on_twai_tx_done_isr(twai_node_handle_t handle,
                         const twai_tx_done_event_data_t *edata,
                         void *user_ctx) {
  (void)handle;
  BusContext *ctx = static_cast<BusContext *>(user_ctx);
  if (ctx != nullptr && edata != nullptr && edata->done_tx_frame != nullptr) {
    for (uint8_t i = 0; i < TX_POOL_SLOTS; ++i) {
      if (&ctx->tx_slots[i].frame == edata->done_tx_frame) {
        ctx->tx_slots[i].tx_ok = edata->is_tx_success;
        ctx->tx_slots[i].done  = true;
        ctx->tx_slots[i].in_use = false;
        break;
      }
    }
    if (!edata->is_tx_success) {
      if (s_vbat_cached_mv >= 8000U) { ctx->err_pulse_pending = true; }
      ctx->tx_fail_recovery_pending = true;
      ctx->tx_fail_ms = (uint32_t)(xTaskGetTickCountFromISR() * portTICK_PERIOD_MS);
    } else {
      ctx->bus_off_latched = false;
      ctx->tx_fail_recovery_pending = false;
    }
  }
  return false;
}

bool IRAM_ATTR on_twai_rx_done_isr(twai_node_handle_t handle,
                         const twai_rx_done_event_data_t *edata,
                         void *user_ctx) {
  (void)edata;
  BusContext *ctx = static_cast<BusContext *>(user_ctx);
  uint8_t raw_buf[8];
  for (uint8_t z = 0; z < 8U; ++z) { raw_buf[z] = 0U; }
  twai_frame_t rx_frame;
  rx_frame = {};
  rx_frame.buffer = raw_buf;
  rx_frame.buffer_len = sizeof(raw_buf);

  if (twai_node_receive_from_isr(handle, &rx_frame) == ESP_OK) {
    GunkCanMsg msg;
    msg.bus = (ctx != nullptr) ? ctx->bus_idx : 0;
    msg.extd = (rx_frame.header.ide != 0);
    msg.rtr = (rx_frame.header.rtr != 0);
    uint16_t len = (rx_frame.header.dlc <= 8U) ? (uint16_t)rx_frame.header.dlc : 8U;
    if (len > 8U) len = 8U;
    msg.dlc = (uint8_t)len;
    msg.id = rx_frame.header.id & (msg.extd ? TWAI_EXT_ID_MASK : TWAI_STD_ID_MASK);
    msg.timestamp_us = (uint32_t)esp_timer_get_time();
    for (uint8_t z = 0; z < 8U; ++z) { msg.data[z] = raw_buf[z]; }

    if (ctx != nullptr) {
      ctx->bus_off_latched = false;
      ctx->tx_fail_recovery_pending = false;
      ctx->valid_rx_seen = true;
      ctx->rx_pulse_pending = true;
    }
    if (msg.bus < CAN_BUS_COUNT) {
      __atomic_fetch_add(&s_can_rx_cnt[msg.bus], 1UL, __ATOMIC_RELAXED);
    }
    // Deferred gdBlkxC6OnCanRx to task-context gunkdong_twai_rx_pop()

    // Passive digital VBAT snoop fallback (OBD Mode $01 PID $42 Control Module Voltage)
    if (!msg.extd && !msg.rtr && msg.dlc >= 5 &&
        (msg.id >= 0x7E8U && msg.id <= 0x7EFU) &&
        msg.data[1] == 0x41U && msg.data[2] == 0x42U) {
      uint16_t mv = (uint16_t)(((uint16_t)msg.data[3] << 8) | msg.data[4]);
      if (mv >= 5000U && mv <= 20000U) {
        const uint32_t ms = (uint32_t)(xTaskGetTickCountFromISR() * portTICK_PERIOD_MS);
        s_can_snoop_vbat_mv = mv;
        s_can_snoop_ms = (ms != 0U) ? ms : 1U;
      }
    }

    rx_ring_push_isr(msg);
  }
  return false;
}

bool IRAM_ATTR on_twai_state_change_isr(twai_node_handle_t handle,
                              const twai_state_change_event_data_t *edata,
                              void *user_ctx) {
  (void)handle;
  BusContext *ctx = static_cast<BusContext *>(user_ctx);
  if (ctx != nullptr && edata != nullptr) {
    if (edata->new_sta == TWAI_ERROR_BUS_OFF) {
      ctx->bus_off_latched = true;
      if (s_vbat_cached_mv >= 8000U) { ctx->err_pulse_pending = true; }
    } else if (edata->new_sta == TWAI_ERROR_ACTIVE) {
      ctx->bus_off_latched = false;
    }
  }
  return false;
}

bool IRAM_ATTR on_twai_error_isr(twai_node_handle_t handle,
                       const twai_error_event_data_t *edata,
                       void *user_ctx) {
  (void)handle;
  (void)edata;
  BusContext *ctx = static_cast<BusContext *>(user_ctx);
  if (ctx != nullptr) {
    ctx->rx_missed_cnt++;
    bool tx_active = ctx->valid_rx_seen;
    for (uint8_t i = 0; !tx_active && i < TX_POOL_SLOTS; ++i) {
      if (ctx->tx_slots[i].in_use) {
        tx_active = true;
      }
    }
    if (tx_active) {
      if (s_vbat_cached_mv >= 8000U) { ctx->err_pulse_pending = true; }
    }
  }
  return false;
}

void apply_swcan_pins(SwcanMode mode) {
  s_swcan_mode = mode;
  if (!s_host_can_active && mode != SWCAN_MODE_SLEEP) {
    digitalWrite(PIN_SWCAN_M0, LOW);
    digitalWrite(PIN_SWCAN_M1, LOW);
    return;
  }
  // TH8056KDC / NCV7356 truth table:
  //   0 (Sleep)      : M0=0, M1=0
  //   1 (83.333k HS) : M0=1, M1=0
  //   2 (12V HVWU)   : M0=0, M1=1
  //   3 (33.333k Nrm): M0=1, M1=1
  if (mode == SWCAN_MODE_HVWU_12V) {
    __atomic_fetch_add(&s_hvwu_pulse_cnt, 1UL, __ATOMIC_RELAXED);
  }
  const int m0 = (mode == SWCAN_MODE_HS_83K || mode == SWCAN_MODE_NORMAL_33K) ? HIGH : LOW;
  const int m1 = (mode == SWCAN_MODE_HVWU_12V || mode == SWCAN_MODE_NORMAL_33K) ? HIGH : LOW;
  digitalWrite(PIN_SWCAN_M0, m0);
  digitalWrite(PIN_SWCAN_M1, m1);
  s_swcan_mode = mode;
}

bool create_and_start_bus(BusContext &ctx) {
  if (ctx.handle != nullptr) {
    twai_node_disable(ctx.handle);
    twai_node_delete(ctx.handle);
    ctx.handle = nullptr;
  }

  for (uint8_t i = 0; i < TX_POOL_SLOTS; ++i) {
    ctx.tx_slots[i].in_use = false;
    ctx.tx_slots[i].done   = false;
    ctx.tx_slots[i].tx_ok  = false;
  }
  ctx.bus_off_latched = false;
  ctx.tx_fail_recovery_pending = false;
  ctx.valid_rx_seen = false;
  ctx.rx_missed_cnt = 0;

  if (!s_host_can_active) {
    pinMode(ctx.tx_pin, OUTPUT);
    digitalWrite(ctx.tx_pin, HIGH);
    pinMode(ctx.rx_pin, INPUT_PULLUP);
    return true;
  }
  if (!ctx.enabled || ctx.bitrate < 5000UL || ctx.bitrate > 1000000UL) {
    return true;
  }

  twai_onchip_node_config_t cfg;
  memset(&cfg, 0, sizeof(cfg));
  cfg.io_cfg.tx = (gpio_num_t)ctx.tx_pin;
  cfg.io_cfg.rx = (gpio_num_t)ctx.rx_pin;
  cfg.io_cfg.quanta_clk_out = (gpio_num_t)-1;
  cfg.io_cfg.bus_off_indicator = (gpio_num_t)-1;
  cfg.bit_timing.bitrate = ctx.bitrate;
  cfg.bit_timing.sp_permill = 800; // 80.0% automotive CAN / GMW3089 sample point
  cfg.timestamp_resolution_hz = 0;
  cfg.fail_retry_cnt = 15;         // Bounded retries prevent TX slot starvation on open bench
  cfg.tx_queue_depth = TX_QUEUE_DEPTH;
  cfg.intr_priority = 0;
  cfg.flags.enable_listen_only = ctx.listen_only ? 1U : 0U;

  if (twai_new_node_onchip(&cfg, &ctx.handle) != ESP_OK || ctx.handle == nullptr) {
    ctx.handle = nullptr;
    return false;
  }

  // Keep RX line pulled HIGH (recessive) on 5V USB bench / bare SuperMini so unpowered
  // open-drain transceivers or floating RX pins never cause TWAI error ISR storms.
  (void)gpio_pulldown_dis((gpio_num_t)ctx.rx_pin);
  (void)gpio_pullup_en((gpio_num_t)ctx.rx_pin);

  twai_event_callbacks_t cbs;
  memset(&cbs, 0, sizeof(cbs));
  cbs.on_tx_done = on_twai_tx_done_isr;
  cbs.on_rx_done = on_twai_rx_done_isr;
  cbs.on_state_change = on_twai_state_change_isr;
  // CRITICAL: Do NOT register cbs.on_error (BEI)! On 5V USB bench (VBAT=0V), unpowered
  // TH8056 SW-CAN / transceiver RXD can sit dominant LOW and fire >50,000 BEI ISRs/sec,
  // starving the single-core ESP32-C6 BLE Link Layer during 150 us CONNECT_IND turnaround.
  cbs.on_error = nullptr;
  (void)on_twai_error_isr;

  if (twai_node_register_event_callbacks(ctx.handle, &cbs, &ctx) != ESP_OK) {
    twai_node_delete(ctx.handle);
    ctx.handle = nullptr;
    return false;
  }

  twai_mask_filter_config_t fcfg;
  memset(&fcfg, 0, sizeof(fcfg));
  if (ctx.has_filter && ctx.filter_mask != 0) {
    fcfg.id = ctx.filter_id;
    fcfg.mask = ctx.filter_mask;
    fcfg.is_ext = ctx.filter_ext ? 1U : 0U;
  } else {
    fcfg.id = 0;
    fcfg.mask = 0; // Accept all 11-bit and 29-bit Classic CAN frames
    fcfg.is_ext = 0;
  }
  fcfg.no_fd = 1;
  twai_node_config_mask_filter(ctx.handle, 0, &fcfg);

  // CRITICAL HARDWARE FIX: esp_twai_onchip.c's twai_hal_init() unconditionally enables
  // BEI (bit 7 = 0x80), ALI (bit 6 = 0x40), and EPI (bit 5 = 0x20) in TWAIx.interrupt_enable
  // even when cbs.on_error == nullptr! On 5V USB bench (VBAT=0V), unpowered TH8056 / CAN
  // transceivers clamp RXD dominant LOW and fire _node_isr_main up to 83,333 times/sec on the
  // single-core C6, starving BLE Slave Connection Events #0..#5 (HCI 0x3E / 0x23e).
  // Clear BEI|ALI|EPI in Reset Mode before twai_node_enable() (keeping RI|TI|EI active).
  {
#if GD_HAS_PCR_STRUCT
    if (PCR.twai0_conf.twai0_clk_en && !PCR.twai0_conf.twai0_rst_en) { TWAI0.interrupt_enable.val &= ~0xE0UL; }
    if (PCR.twai1_conf.twai1_clk_en && !PCR.twai1_conf.twai1_rst_en) { TWAI1.interrupt_enable.val &= ~0xE0UL; }
#else
    twai_dev_t *hw = (ctx.bus_idx == CAN_BUS_PBUS) ? &TWAI0 : &TWAI1;
    hw->interrupt_enable.val &= ~0xE0UL;
#endif
  }

  if (twai_node_enable(ctx.handle) != ESP_OK) {
    twai_node_delete(ctx.handle);
    ctx.handle = nullptr;
    return false;
  }
  return true;
}

} // namespace

bool gunkdong_twai_init() {
  // Initialize TH8056KDC SW-CAN mode pins to 33.333 kbps Normal Mode (M0=1, M1=1)
  pinMode(PIN_SWCAN_M0, OUTPUT);
  pinMode(PIN_SWCAN_M1, OUTPUT);
  apply_swcan_pins(SWCAN_MODE_NORMAL_33K);

  // Configure official capless GPIO0 VBAT ADC input + persisted NVS calibration & auto-attenuation
  load_vbat_cal_nvs();
  analogReadResolution(12);
  apply_vbat_adc_attenuation(true);
  (void)analogReadMilliVolts(PIN_VBAT_ADC);
  (void)gpio_pullup_dis((gpio_num_t)PIN_VBAT_ADC);
  (void)rtc_gpio_pullup_dis((gpio_num_t)PIN_VBAT_ADC);
  (void)rtc_gpio_pulldown_dis((gpio_num_t)PIN_VBAT_ADC);
  (void)gpio_pulldown_dis((gpio_num_t)PIN_VBAT_ADC);
  bool pop = false;
  s_vbat_cached_mv = gunkdong_read_vbat_mv(&pop);
  s_vbat_adc_pop   = pop;
  s_vbat_cache_ms  = millis();

  SemaphoreHandle_t prev_mtx[CAN_BUS_COUNT] = {s_bus[0].mtx, s_bus[1].mtx};
  memset(s_bus, 0, sizeof(s_bus));
  for (uint8_t b = 0; b < CAN_BUS_COUNT; ++b) {
    s_bus[b].mtx = (prev_mtx[b] != nullptr) ? prev_mtx[b] : xSemaphoreCreateMutex();
  }

  // Bus 0: TWAI0 = 500 kbps P-Bus (GPIO20 TX, GPIO19 RX)
  s_bus[CAN_BUS_PBUS].bus_idx = CAN_BUS_PBUS;
  s_bus[CAN_BUS_PBUS].tx_pin = PIN_PBUS_TX;
  s_bus[CAN_BUS_PBUS].rx_pin = PIN_PBUS_RX;
  s_bus[CAN_BUS_PBUS].bitrate = PBUS_DEFAULT_BITRATE;
  s_bus[CAN_BUS_PBUS].enabled = true;
  s_bus[CAN_BUS_PBUS].listen_only = false;

  // Bus 1: TWAI1 = 33.333 kbps SW-CAN I-Bus (GPIO18 TX, GPIO14 RX)
  s_bus[CAN_BUS_IBUS].bus_idx = CAN_BUS_IBUS;
  s_bus[CAN_BUS_IBUS].tx_pin = PIN_IBUS_TX;
  s_bus[CAN_BUS_IBUS].rx_pin = PIN_IBUS_RX;
  s_bus[CAN_BUS_IBUS].bitrate = IBUS_NORMAL_BITRATE;
  s_bus[CAN_BUS_IBUS].enabled = true;
  s_bus[CAN_BUS_IBUS].listen_only = false;

  const bool ok0 = create_and_start_bus(s_bus[CAN_BUS_PBUS]);
  const bool ok1 = create_and_start_bus(s_bus[CAN_BUS_IBUS]);
  return ok0 && ok1;
}

void gunkdong_twai_set_host_active(bool active) {
  if (s_host_can_active == active) { return; }
  s_host_can_active = active;
  portENTER_CRITICAL(&s_ring_mux);
  s_rx_tail = s_rx_head;
  s_rx_overflow = false;
  portEXIT_CRITICAL(&s_ring_mux);
  if (active) {
    apply_swcan_pins(s_swcan_mode);
    for (uint8_t b = 0; b < CAN_BUS_COUNT; ++b) {
      BusContext &ctx = s_bus[b];
      if (ctx.mtx != nullptr) xSemaphoreTake(ctx.mtx, portMAX_DELAY);
      (void)create_and_start_bus(ctx);
      if (ctx.mtx != nullptr) xSemaphoreGive(ctx.mtx);
    }
  } else {
    for (uint8_t b = 0; b < CAN_BUS_COUNT; ++b) {
      BusContext &ctx = s_bus[b];
      if (ctx.mtx != nullptr) xSemaphoreTake(ctx.mtx, portMAX_DELAY);
      (void)create_and_start_bus(ctx);
      if (ctx.mtx != nullptr) xSemaphoreGive(ctx.mtx);
    }
    digitalWrite(PIN_SWCAN_M0, LOW);
    digitalWrite(PIN_SWCAN_M1, LOW);
    portENTER_CRITICAL(&s_ring_mux);
    s_rx_tail = s_rx_head;
    portEXIT_CRITICAL(&s_ring_mux);
  }
}

bool gunkdong_twai_is_host_active() { return s_host_can_active; }

bool gunkdong_twai_reconfig(uint8_t bus, uint32_t bitrate, bool listen_only, bool enabled) {
  if (bus >= CAN_BUS_COUNT) {
    return false;
  }
  BusContext &ctx = s_bus[bus];
  if (ctx.mtx != nullptr) xSemaphoreTake(ctx.mtx, portMAX_DELAY);
  if (ctx.enabled == enabled &&
      ctx.bitrate == bitrate &&
      ctx.listen_only == listen_only &&
      (!enabled || ctx.handle != nullptr)) {
    if (ctx.mtx != nullptr) xSemaphoreGive(ctx.mtx);
    return true;
  }
  ctx.bitrate = bitrate;
  ctx.listen_only = listen_only;
  ctx.enabled = enabled;
  const bool ok = create_and_start_bus(ctx);
  if (ctx.mtx != nullptr) xSemaphoreGive(ctx.mtx);
  return ok;
}

bool gunkdong_twai_set_filter(uint8_t bus, uint32_t id, uint32_t mask, bool is_ext) {
  if (bus >= CAN_BUS_COUNT) {
    return false;
  }
  BusContext &ctx = s_bus[bus];
  if (ctx.mtx != nullptr) xSemaphoreTake(ctx.mtx, portMAX_DELAY);
  ctx.has_filter = (mask != 0);
  ctx.filter_id = id;
  ctx.filter_mask = mask;
  ctx.filter_ext = is_ext;
  if (ctx.handle == nullptr) {
    if (ctx.mtx != nullptr) xSemaphoreGive(ctx.mtx);
    return true;
  }
  twai_node_disable(ctx.handle);
  twai_mask_filter_config_t fcfg;
  memset(&fcfg, 0, sizeof(fcfg));
  fcfg.id = ctx.has_filter ? id : 0;
  fcfg.mask = ctx.has_filter ? mask : 0;
  fcfg.is_ext = (ctx.has_filter && is_ext) ? 1U : 0U;
  fcfg.no_fd = 1;
  const esp_err_t ferr = twai_node_config_mask_filter(ctx.handle, 0, &fcfg);
  const esp_err_t eerr = twai_node_enable(ctx.handle);
  if (ctx.mtx != nullptr) xSemaphoreGive(ctx.mtx);
  return (ferr == ESP_OK) && (eerr == ESP_OK);
}

GdTwaiTxStatus gunkdong_twai_tx_ex(uint8_t bus, uint32_t id, bool extd, bool rtr,
                                   const uint8_t *data, uint8_t dlc, int timeout_ms) {
  if (bus >= CAN_BUS_COUNT || dlc > 8U) {
    return GD_TWAI_TX_BAD_ARG;
  }
  if (!extd && (rtr ? gunkdong_is_sdm_airbag_tx_id(id)
                    : !gunkdong_is_safe_sdm_raw_can_tx(id, data, dlc))) {
    return GD_TWAI_TX_BAD_ARG;
  }
  if (s_hil_storm_mode) {
    // HIL CAN-storm synthetic mode: ZERO external TWAI hardware TX!
    if (bus < CAN_BUS_COUNT) {
      __atomic_fetch_add(&s_can_tx_cnt[bus], 1UL, __ATOMIC_RELAXED);
    }
    gunkdong_led_pulse_can();
    if (s_hil_tx_hook != nullptr) {
      s_hil_tx_hook(bus, id, extd, rtr, data, dlc);
    }
    return GD_TWAI_TX_OK;
  }
  if (!s_host_can_active) { gunkdong_twai_set_host_active(true); }
  BusContext &ctx = s_bus[bus];
  if (ctx.mtx != nullptr) xSemaphoreTake(ctx.mtx, portMAX_DELAY);

  auto unlock_and_return = [&](GdTwaiTxStatus st) -> GdTwaiTxStatus {
    if (ctx.mtx != nullptr) xSemaphoreGive(ctx.mtx);
    return st;
  };

  if (!ctx.enabled || ctx.listen_only || ctx.handle == nullptr) {
    return unlock_and_return(GD_TWAI_TX_DISABLED);
  }

  twai_node_status_t st;
  memset(&st, 0, sizeof(st));
  if (twai_node_get_info(ctx.handle, &st, nullptr) == ESP_OK) {
    if (ctx.bus_off_latched || st.state == TWAI_ERROR_BUS_OFF) {
      (void)create_and_start_bus(ctx);
      if (gunkdong_peek_vbat_mv() >= 8000U) { gunkdong_led_pulse_error(150); }
      return unlock_and_return(GD_TWAI_TX_BUS_OFF);
    }
    if (st.state == TWAI_ERROR_PASSIVE && !ctx.valid_rx_seen) {
      (void)create_and_start_bus(ctx);
      if (ctx.handle == nullptr) {
        return unlock_and_return(GD_TWAI_TX_DISABLED);
      }
    }
  } else if (ctx.bus_off_latched) {
    (void)create_and_start_bus(ctx);
    if (gunkdong_peek_vbat_mv() >= 8000U) { gunkdong_led_pulse_error(150); }
    return unlock_and_return(GD_TWAI_TX_BUS_OFF);
  }

  const uint32_t now_ms = millis();
  TxFrameSlot *slot = nullptr;
  for (uint8_t n = 0; n < TX_POOL_SLOTS; ++n) {
    const uint8_t idx = (uint8_t)((ctx.tx_alloc_cursor + n) % TX_POOL_SLOTS);
    if (!ctx.tx_slots[idx].in_use ||
        ((uint32_t)(now_ms - ctx.tx_slots[idx].queued_ms) > 500U)) {
      slot = &ctx.tx_slots[idx];
      ctx.tx_alloc_cursor = (uint8_t)((idx + 1U) % TX_POOL_SLOTS);
      break;
    }
  }
  if (slot == nullptr) {
    (void)create_and_start_bus(ctx);
    return unlock_and_return(GD_TWAI_TX_TIMEOUT);
  }

  memset(&slot->frame, 0, sizeof(slot->frame));
  memset(slot->data, 0, sizeof(slot->data));
  if (data != nullptr && dlc > 0U && !rtr) {
    memcpy(slot->data, data, dlc);
  }

  slot->frame.header.id = id & (extd ? TWAI_EXT_ID_MASK : TWAI_STD_ID_MASK);
  slot->frame.header.dlc = dlc;
  slot->frame.header.ide = extd ? 1U : 0U;
  slot->frame.header.rtr = rtr ? 1U : 0U;
  slot->frame.header.fdf = 0;
  slot->frame.buffer = (!rtr && dlc > 0U) ? slot->data : nullptr;
  slot->frame.buffer_len = (!rtr) ? dlc : 0U;

  slot->queued_ms = now_ms;
  slot->done      = false;
  slot->tx_ok     = false;
  slot->in_use    = true;

  const int q_wait_ms = (timeout_ms > 0) ? timeout_ms : 15;
  const esp_err_t err = twai_node_transmit(ctx.handle, &slot->frame, q_wait_ms);
  if (err != ESP_OK) {
    slot->in_use = false;
    bool was_boff = ctx.bus_off_latched;
    memset(&st, 0, sizeof(st));
    if (twai_node_get_info(ctx.handle, &st, nullptr) == ESP_OK && st.state == TWAI_ERROR_BUS_OFF) {
      was_boff = true;
    }
    (void)create_and_start_bus(ctx);
    gunkdong_led_pulse_error(120);
    return unlock_and_return(was_boff ? GD_TWAI_TX_BUS_OFF : GD_TWAI_TX_TIMEOUT);
  }

  // Wait for actual CAN bus ACK (TI ISR sets slot->done & slot->tx_ok) while monitoring
  // TWAI controller state for Bus-Off or Error-Passive (16 consecutive un-ACKed retries).
  uint32_t eff_ms = (timeout_ms > 0) ? (uint32_t)timeout_ms : 25UL;
  const uint32_t min_ms = (bus == CAN_BUS_IBUS) ? 25UL : 10UL;
  if (eff_ms < min_ms) eff_ms = min_ms;
  const int64_t t0_us = esp_timer_get_time();
  const int64_t budget_us = (int64_t)eff_ms * 1000LL;
  uint8_t poll_div = 0;

  while ((esp_timer_get_time() - t0_us) < budget_us) {
    if (slot->done) {
      if (slot->tx_ok) {
        memset(&st, 0, sizeof(st));
        if (twai_node_get_info(ctx.handle, &st, nullptr) == ESP_OK &&
            st.state == TWAI_ERROR_BUS_OFF) {
          (void)create_and_start_bus(ctx);
          if (gunkdong_peek_vbat_mv() >= 8000U) { gunkdong_led_pulse_error(150); }
          return unlock_and_return(GD_TWAI_TX_BUS_OFF);
        }
        __atomic_fetch_add(&s_can_tx_cnt[bus], 1UL, __ATOMIC_RELAXED);
        gunkdong_led_pulse_can();
        return unlock_and_return(GD_TWAI_TX_OK);
      }
      const bool boff = ctx.bus_off_latched;
      (void)create_and_start_bus(ctx);
      gunkdong_led_pulse_error(120);
      return unlock_and_return(boff ? GD_TWAI_TX_BUS_OFF : GD_TWAI_TX_NO_ACK);
    }

    if ((++poll_div & 0x07U) == 0U) {
      memset(&st, 0, sizeof(st));
      if (twai_node_get_info(ctx.handle, &st, nullptr) == ESP_OK) {
        if (ctx.bus_off_latched || st.state == TWAI_ERROR_BUS_OFF) {
          (void)create_and_start_bus(ctx);
          if (gunkdong_peek_vbat_mv() >= 8000U) { gunkdong_led_pulse_error(150); }
          return unlock_and_return(GD_TWAI_TX_BUS_OFF);
        }
        if (st.state == TWAI_ERROR_PASSIVE) {
          // 16 consecutive un-ACKed CAN attempts hit Error-Passive (0 peers ACKed on bus):
          // Abort infinite retransmission and reset the stalled TX buffer cleanly.
          (void)create_and_start_bus(ctx);
          gunkdong_led_pulse_error(120);
          return unlock_and_return(GD_TWAI_TX_NO_ACK);
        }
      }
    }
    delayMicroseconds(40);
  }

  if (slot->done && slot->tx_ok && !ctx.bus_off_latched) {
    __atomic_fetch_add(&s_can_tx_cnt[bus], 1UL, __ATOMIC_RELAXED);
    gunkdong_led_pulse_can();
    return unlock_and_return(GD_TWAI_TX_OK);
  }

  bool was_boff = ctx.bus_off_latched;
  bool was_epass = false;
  memset(&st, 0, sizeof(st));
  if (twai_node_get_info(ctx.handle, &st, nullptr) == ESP_OK) {
    if (st.state == TWAI_ERROR_BUS_OFF) was_boff = true;
    if (st.state == TWAI_ERROR_PASSIVE || st.tx_error_count > 0U) was_epass = true;
  }
  (void)create_and_start_bus(ctx);
  gunkdong_led_pulse_error(120);
  return unlock_and_return(was_boff ? GD_TWAI_TX_BUS_OFF
                                    : (was_epass ? GD_TWAI_TX_NO_ACK : GD_TWAI_TX_TIMEOUT));
}

bool gunkdong_twai_tx(uint8_t bus, uint32_t id, bool extd, bool rtr,
                      const uint8_t *data, uint8_t dlc, int timeout_ms) {
  return gunkdong_twai_tx_ex(bus, id, extd, rtr, data, dlc, timeout_ms) == GD_TWAI_TX_OK;
}

bool gunkdong_twai_rx_pop(GunkCanMsg &out_msg) {
  while (true) {
    GunkCanMsg msg;
    portENTER_CRITICAL(&s_ring_mux);
    const uint16_t tail = s_rx_tail;
    if (tail == s_rx_head) {
      portEXIT_CRITICAL(&s_ring_mux);
      return false;
    }
    msg = s_rx_ring[tail];
    s_rx_tail = (uint16_t)((tail + 1U) % RX_RING_SIZE);
    portEXIT_CRITICAL(&s_ring_mux);
    if (!msg.rtr && gdBlkxC6OnCanRx(msg.bus, msg.id, msg.data, msg.dlc, msg.extd)) {
      continue;
    }
    out_msg = msg;
    return true;
  }
}

void gunkdong_twai_rx_clear(uint8_t bus) {
  portENTER_CRITICAL(&s_ring_mux);
  if (bus == 0xFF) {
    s_rx_tail = s_rx_head;
    portEXIT_CRITICAL(&s_ring_mux);
    return;
  }
  uint16_t rd = s_rx_tail, wr = s_rx_tail;
  const uint16_t hd = s_rx_head;
  while (rd != hd) {
    if (s_rx_ring[rd].bus != bus) {
      if (wr != rd) { s_rx_ring[wr] = s_rx_ring[rd]; }
      wr = (uint16_t)((wr + 1U) % RX_RING_SIZE);
    }
    rd = (uint16_t)((rd + 1U) % RX_RING_SIZE);
  }
  s_rx_head = wr;
  portEXIT_CRITICAL(&s_ring_mux);
}

void gunkdong_twai_service() {
  const uint32_t now_ms = millis();
  if (s_host_can_active && (s_vbat_cache_ms == 0U || (uint32_t)(now_ms - s_vbat_cache_ms) >= 500UL)) {
    bool pop = false;
    s_vbat_cache_ms  = (now_ms != 0U) ? now_ms : 1U;
    s_vbat_cached_mv = gunkdong_read_vbat_mv(&pop);
    s_vbat_adc_pop   = pop;
  }
  for (uint8_t b = 0; b < CAN_BUS_COUNT; ++b) {
    BusContext &ctx = s_bus[b];
    if (ctx.rx_pulse_pending) {
      ctx.rx_pulse_pending = false;
      gunkdong_led_note_can_seen();
    }
    if (ctx.err_pulse_pending) {
      ctx.err_pulse_pending = false;
      s_vbat_cache_ms  = (now_ms != 0U) ? now_ms : 1U;
      s_vbat_cached_mv = gunkdong_read_vbat_mv(nullptr);
      if (s_vbat_cached_mv >= 8000U) { gunkdong_led_pulse_error(150); }
    }

    if (ctx.mtx != nullptr && xSemaphoreTake(ctx.mtx, 0) != pdTRUE) {
      continue;
    }

    bool any_tx_in_flight = false;
    for (uint8_t s = 0; s < TX_POOL_SLOTS; ++s) {
      if (ctx.tx_slots[s].in_use && (uint32_t)(now_ms - ctx.tx_slots[s].queued_ms) <= 250UL) {
        any_tx_in_flight = true;
        break;
      }
    }

    if (ctx.valid_rx_seen) {
      ctx.valid_rx_seen = false;
      ctx.bus_off_latched = false;
      ctx.tx_fail_recovery_pending = false;
      ctx.rx_missed_cnt = 0;
      if (ctx.handle != nullptr && !any_tx_in_flight &&
          (ctx.last_recover_ms == 0U || (uint32_t)(now_ms - ctx.last_recover_ms) >= 1500UL)) {
        twai_node_status_t st;
        memset(&st, 0, sizeof(st));
        if (twai_node_get_info(ctx.handle, &st, nullptr) == ESP_OK &&
            (st.state == TWAI_ERROR_BUS_OFF ||
             (st.state == TWAI_ERROR_PASSIVE && st.tx_error_count >= 128U))) {
          ctx.last_recover_ms = (now_ms != 0U) ? now_ms : 1U;
          (void)create_and_start_bus(ctx);
        }
      }
    } else if (ctx.bus_off_latched && ctx.handle != nullptr &&
               (ctx.last_recover_ms == 0U || (uint32_t)(now_ms - ctx.last_recover_ms) >= 1500UL)) {
      ctx.bus_off_latched = false;
      ctx.tx_fail_recovery_pending = false;
      ctx.rx_missed_cnt = 0;
      ctx.last_recover_ms = (now_ms != 0U) ? now_ms : 1U;
      if (twai_node_recover(ctx.handle) != ESP_OK && !any_tx_in_flight) {
        (void)create_and_start_bus(ctx);
      }
    } else if (ctx.tx_fail_recovery_pending && ctx.handle != nullptr &&
               !any_tx_in_flight && (uint32_t)(now_ms - ctx.tx_fail_ms) >= 250UL &&
               (ctx.last_recover_ms == 0U || (uint32_t)(now_ms - ctx.last_recover_ms) >= 1500UL)) {
      // Recover cleanly once from un-ACKed desk transmit (throttled >=1.5s so bench never loops)
      ctx.tx_fail_recovery_pending = false;
      ctx.bus_off_latched = false;
      ctx.rx_missed_cnt = 0;
      ctx.last_recover_ms = (now_ms != 0U) ? now_ms : 1U;
      (void)create_and_start_bus(ctx);
    }

    if (ctx.mtx != nullptr) {
      xSemaphoreGive(ctx.mtx);
    }
  }
  if (s_rx_overflow) {
    s_rx_overflow = false;
    gunkdong_led_pulse_error(100);
  }
}

bool gunkdong_twai_is_enabled(uint8_t bus) {
  return (bus < CAN_BUS_COUNT) ? (s_bus[bus].enabled && s_bus[bus].handle != nullptr) : false;
}

bool gunkdong_twai_is_listen_only(uint8_t bus) {
  return (bus < CAN_BUS_COUNT) ? s_bus[bus].listen_only : false;
}

uint32_t gunkdong_twai_get_bitrate(uint8_t bus) {
  return (bus < CAN_BUS_COUNT) ? s_bus[bus].bitrate : 0;
}

uint8_t gunkdong_twai_get_error_flags(uint8_t bus) {
  if (bus >= CAN_BUS_COUNT || s_bus[bus].handle == nullptr) {
    return 0;
  }
  twai_node_status_t st;
  memset(&st, 0, sizeof(st));
  if (twai_node_get_info(s_bus[bus].handle, &st, nullptr) != ESP_OK) {
    return 0;
  }
  uint8_t flags = 0;
  if (s_bus[bus].tx_fail_recovery_pending && st.state != TWAI_ERROR_BUS_OFF) {
    return 0;
  }
  if (st.state == TWAI_ERROR_WARNING) flags |= 0x04;
  if (st.state == TWAI_ERROR_PASSIVE) flags |= 0x20;
  if (st.state == TWAI_ERROR_BUS_OFF) flags |= 0x80;
  return flags;
}

void gunkdong_swcan_set_mode(SwcanMode mode, bool auto_reconfig_bitrate) {
  apply_swcan_pins(mode);
  if (auto_reconfig_bitrate) {
    if (mode == SWCAN_MODE_HS_83K) {
      gunkdong_twai_reconfig(CAN_BUS_IBUS, IBUS_HISPEED_BITRATE,
                             s_bus[CAN_BUS_IBUS].listen_only, true);
    } else if (mode == SWCAN_MODE_NORMAL_33K) {
      gunkdong_twai_reconfig(CAN_BUS_IBUS, IBUS_NORMAL_BITRATE,
                             s_bus[CAN_BUS_IBUS].listen_only, true);
    }
  }
}

SwcanMode gunkdong_swcan_get_mode() {
  return s_swcan_mode;
}

uint32_t gunkdong_swcan_get_hvwu_pulse_count() {
  return __atomic_load_n(&s_hvwu_pulse_cnt, __ATOMIC_RELAXED);
}

bool gunkdong_swcan_hvwu_pulse(uint32_t wake_id, uint16_t pulse_ms, uint16_t settle_ms) {
  __atomic_fetch_add(&s_hvwu_pulse_cnt, 1UL, __ATOMIC_RELAXED);
  if (s_hil_storm_mode) {
    // HIL CAN-storm synthetic mode: ZERO external TWAI / HVWU hardware TX!
    return true;
  }
  if (!s_host_can_active) { gunkdong_twai_set_host_active(true); }
  if (wake_id == 0) wake_id = 0x100U;
  if (pulse_ms == 0) pulse_ms = 5U;
  if (settle_ms == 0) settle_ms = 150U;

  // Ensure TWAI1 is running at 33.333 kbps Normal timing for GMW3089 wake frame
  if (!gunkdong_twai_is_enabled(CAN_BUS_IBUS) ||
      gunkdong_twai_is_listen_only(CAN_BUS_IBUS) ||
      gunkdong_twai_get_bitrate(CAN_BUS_IBUS) != IBUS_NORMAL_BITRATE) {
    gunkdong_twai_reconfig(CAN_BUS_IBUS, IBUS_NORMAL_BITRATE, false, true);
  }

  gunkdong_led_set_hvwu(true);
  // Counted once at gunkdong_swcan_hvwu_pulse entry; apply M0=0, M1=1 directly without double-counting
  s_swcan_mode = SWCAN_MODE_HVWU_12V;
  digitalWrite(PIN_SWCAN_M0, LOW);
  digitalWrite(PIN_SWCAN_M1, HIGH);
  delayMicroseconds(300);

  const uint8_t wake_payload[8] = {0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00};
  const bool tx_ok = gunkdong_twai_tx(CAN_BUS_IBUS, wake_id, false, false,
                                      wake_payload, 8, (int)pulse_ms + 15);
  if (s_bus[CAN_BUS_IBUS].handle != nullptr) {
    twai_node_transmit_wait_all_done(s_bus[CAN_BUS_IBUS].handle, (int)pulse_ms + 20);
  }
  delay(pulse_ms);

  // Return TH8056KDC to 33.333 kbps Normal Mode (M0=1, M1=1) and allow ECUs to settle
  apply_swcan_pins(SWCAN_MODE_NORMAL_33K);
  gunkdong_led_set_hvwu(false);
  delay(settle_ms);
  return tx_ok;
}

uint16_t gunkdong_read_vbat_adc_only_mv(uint16_t *out_raw_adc_mv) {
  const uint16_t adc_mv = sample_gpio0_capless_mv();
  if (out_raw_adc_mv != nullptr) {
    *out_raw_adc_mv = adc_mv;
  }
  if (adc_mv < VBAT_ADC_MIN_VALID_MV) {
    return 0U;
  }
  const uint32_t vbat_mv = ((uint32_t)adc_mv * s_vbat_ratio_milli) / 1000UL +
                           (uint32_t)s_vbat_diode_offset_mv;
  return (vbat_mv > 65535UL) ? 65535U : (uint16_t)vbat_mv;
}

uint16_t gunkdong_read_vbat_mv(bool *out_adc_populated) {
  if (s_hil_storm_mode) {
    if (out_adc_populated != nullptr) *out_adc_populated = true;
    s_vbat_cached_mv = 12600U;
    s_vbat_adc_pop   = true;
    s_vbat_cache_ms  = millis();
    return 12600U;
  }
  uint16_t raw_adc_mv = 0U;
  const uint16_t phys_mv = gunkdong_read_vbat_adc_only_mv(&raw_adc_mv);
  if (raw_adc_mv >= VBAT_ADC_MIN_VALID_MV && phys_mv > 0U) {
    if (out_adc_populated != nullptr) {
      *out_adc_populated = true;
    }
    s_vbat_cached_mv = phys_mv;
    s_vbat_adc_pop   = true;
    s_vbat_cache_ms  = millis();
    return phys_mv;
  }

  if (out_adc_populated != nullptr) {
    *out_adc_populated = false;
  }
  s_vbat_adc_pop = false;

  // Graceful fallback ONLY to fresh (<= 1500 ms) live CAN battery telemetry; otherwise 0 mV
  if (s_can_snoop_vbat_mv != 0U && s_can_snoop_ms != 0U &&
      (uint32_t)(millis() - s_can_snoop_ms) <= VBAT_CAN_FRESH_MAX_MS) {
    s_vbat_cached_mv = s_can_snoop_vbat_mv;
    s_vbat_cache_ms  = millis();
    return s_can_snoop_vbat_mv;
  }
  s_vbat_cached_mv = 0U;
  s_vbat_cache_ms  = millis();
  return 0U;
}

void gunkdong_twai_note_can_vbat_mv(uint16_t mv) {
  if (mv >= 5000U && mv <= 20000U) {
    const uint32_t now_ms = millis();
    s_can_snoop_vbat_mv = mv;
    s_can_snoop_ms = (now_ms != 0U) ? now_ms : 1U;
    if (s_vbat_cached_mv == 0U) {
      s_vbat_cached_mv = mv;
    }
  }
}

uint32_t gunkdong_twai_get_rx_missed(uint8_t bus) {
  return (bus < CAN_BUS_COUNT) ? (s_bus[bus].rx_missed_cnt + s_rx_overflow_cnt) : 0UL;
}

uint32_t gunkdong_twai_get_err_isr_count() {
  uint32_t hw_bus_errs = s_twai_err_isr_cnt;
  for (uint8_t b = 0; b < CAN_BUS_COUNT; ++b) {
    if (s_bus[b].handle != nullptr) {
      twai_node_record_t rec;
      memset(&rec, 0, sizeof(rec));
      if (twai_node_get_info(s_bus[b].handle, nullptr, &rec) == ESP_OK) {
        hw_bus_errs += rec.bus_err_num;
      }
    }
  }
  return hw_bus_errs;
}

uint16_t gunkdong_peek_vbat_mv() {
  return gunkdong_read_vbat_mv(nullptr);
}

uint16_t gunkdong_get_cached_vbat_mv(bool *out_adc_populated) {
  if (s_hil_storm_mode) {
    if (out_adc_populated != nullptr) *out_adc_populated = true;
    return 12600U;
  }
  if (out_adc_populated != nullptr) {
    *out_adc_populated = s_vbat_adc_pop;
  }
  return s_vbat_cached_mv;
}

uint32_t gunkdong_twai_get_rx_count(uint8_t bus) {
  return (bus < CAN_BUS_COUNT) ? __atomic_load_n(&s_can_rx_cnt[bus], __ATOMIC_RELAXED) : 0UL;
}

uint32_t gunkdong_twai_get_tx_count(uint8_t bus) {
  return (bus < CAN_BUS_COUNT) ? __atomic_load_n(&s_can_tx_cnt[bus], __ATOMIC_RELAXED) : 0UL;
}

void gunkdong_twai_note_synthetic_rx(uint8_t bus) {
  if (bus < CAN_BUS_COUNT) {
    __atomic_fetch_add(&s_can_rx_cnt[bus], 1UL, __ATOMIC_RELAXED);
  }
}

void gunkdong_twai_reset_bus_counters() {
  for (uint8_t b = 0; b < CAN_BUS_COUNT; ++b) {
    __atomic_store_n(&s_can_rx_cnt[b], 0UL, __ATOMIC_RELAXED);
    __atomic_store_n(&s_can_tx_cnt[b], 0UL, __ATOMIC_RELAXED);
  }
  __atomic_store_n(&s_hvwu_pulse_cnt, 0UL, __ATOMIC_RELAXED);
}

void gunkdong_twai_set_hil_storm_mode(bool active, GdTwaiHilVirtualTxHook tx_hook) {
  s_hil_tx_hook    = active ? tx_hook : nullptr;
  s_hil_storm_mode = active;
  if (!active) {
    bool pop = false;
    s_vbat_cached_mv = gunkdong_read_vbat_mv(&pop);
    s_vbat_adc_pop   = pop;
  } else {
    s_vbat_cached_mv = 12600U;
    s_vbat_adc_pop   = true;
  }
}

bool gunkdong_twai_is_hil_storm_mode() {
  return s_hil_storm_mode;
}

void gunkdong_twai_hil_inject_rx(const GunkCanMsg &msg) {
  if (msg.bus < CAN_BUS_COUNT) {
    __atomic_fetch_add(&s_can_rx_cnt[msg.bus], 1UL, __ATOMIC_RELAXED);
  }
  portENTER_CRITICAL(&s_ring_mux);
  const uint16_t next = (uint16_t)((s_rx_head + 1U) % RX_RING_SIZE);
  if (next != s_rx_tail) {
    s_rx_ring[s_rx_head] = msg;
    s_rx_head            = next;
  }
  portEXIT_CRITICAL(&s_ring_mux);
}

void gunkdong_vbat_get_cal(GdVbatCalConfig &out_cal) {
  memset(&out_cal, 0, sizeof(out_cal));
  out_cal.ratio_milli     = s_vbat_ratio_milli;
  out_cal.diode_offset_mv = s_vbat_diode_offset_mv;
  uint8_t atten_code      = 0U;
  (void)pick_vbat_attenuation(s_vbat_ratio_milli, &atten_code);
  out_cal.atten_db_code   = atten_code;
  uint16_t raw_mv         = 0U;
  out_cal.calc_vbat_mv    = gunkdong_read_vbat_adc_only_mv(&raw_mv);
  out_cal.raw_adc_mv      = raw_mv;
}

bool gunkdong_vbat_set_cal(uint32_t ratio_milli, uint16_t diode_offset_mv, bool persist_nvs) {
  if (ratio_milli == 0UL) {
    ratio_milli     = VBAT_DEFAULT_RATIO_MILLI;
    diode_offset_mv = VBAT_DEFAULT_DIODE_OFFSET_MV;
  }
  if (ratio_milli < kVbatRatioMin || ratio_milli > kVbatRatioMax ||
      diode_offset_mv > kVbatDiodeMaxMv) {
    return false;
  }
  s_vbat_ratio_milli     = ratio_milli;
  s_vbat_diode_offset_mv = diode_offset_mv;
  apply_vbat_adc_attenuation(true);
  if (persist_nvs) {
    save_vbat_cal_nvs();
  }
  return true;
}

void gunkdong_vbat_factory_reset() {
  s_vbat_ratio_milli     = VBAT_DEFAULT_RATIO_MILLI;
  s_vbat_diode_offset_mv = VBAT_DEFAULT_DIODE_OFFSET_MV;
  apply_vbat_adc_attenuation(true);
  save_vbat_cal_nvs();
}
