/*
 * Gunk Dongle(TM) v2.1 - Commercial Open Single-Client BLE Server
 *   - Broadcasts as "Gunk Dongle-%02X" (e.g. "Gunk Dongle-17") via native NimBLE fields
 *   - Open GATT (zero SMP passkey/bonding) for Android (Pixel / Car Scanner), iOS & GunkDiag P4
 *   - 1 active BLE host at a time; returns to open advertising 150 ms after disconnect
 */
#include "gunkdong_ble.h"
#include "gd_blkx_c6.h"
#include "gunkdong_fw_ota.h"
#include "gunkdong_pins.h"
#include "gunkdong_attest.h"
#include "gunkdong_kline.h"
#include "gunkdong_led.h"
#include "gunkdong_proto_cobs.h"
#include "gunkdong_twai.h"
#include "gunkdong_proto_elm.h"
#include "sdkconfig.h"
#include <Preferences.h>
#include <esp_bt.h>
#include <esp_coexist.h>
#include <esp_mac.h>
#include <esp_phy_init.h>
#include <esp_pm.h>
#include <BLEDevice.h>
#include <BLEServer.h>
#include <BLEUtils.h>
#include <BLEAdvertising.h>
#if defined(CONFIG_BT_NIMBLE_ENABLED) || defined(CONFIG_NIMBLE_ENABLED)
  #include <nimble/hci_common.h>
  #include <host/ble_hs.h>
  #include <host/ble_hs_hci.h>
  #include <host/ble_hs_id.h>
  #include <host/ble_hs_pvcy.h>
  #include <host/ble_gap.h>
  #include <host/ble_store.h>
  extern "C" int      ble_hs_hci_cmd_tx(uint16_t opcode, const void *cmd, uint8_t cmd_len,
                                        void *rsp, uint8_t rsp_len);
  extern "C" void     winWiden_stack_enableSetConstPeerScaVsCmd(bool en);
  extern "C" uint16_t r_ble_ll_customize_peer_sca_get(void);
#elif defined(CONFIG_BT_BLUEDROID_ENABLED) || defined(CONFIG_BLUEDROID_ENABLED)
  #include <BLE2902.h>
  #include <esp_gap_ble_api.h>
#endif
#include <stdarg.h>
#include <string.h>
#include <stdio.h>

#ifndef GD_BLE_SERIAL_DIAG
#define GD_BLE_SERIAL_DIAG 0
#endif

namespace {

static constexpr uint32_t NVS_BLE_MAGIC          = 0x4744423CUL; // "GDB<" fresh PHY RF cal + public MAC open-BLE schema
static constexpr size_t   COBS_RX_RING_SIZE      = 8192U;
static constexpr size_t   ELM_RX_RING_SIZE       = 1024U;
static constexpr size_t   ELM_TX_RING_SIZE       = 2048U;
static constexpr uint16_t NO_CONN                = 0xFFFFU;

static constexpr uint16_t UUID16_SVC_ELM_FFF0    = 0xFFF0U;      // Veepeak / Viecar / Car Scanner
static constexpr uint16_t UUID16_CHR_ELM_FFF1    = 0xFFF1U;      // Read + Notify
static constexpr uint16_t UUID16_CHR_ELM_FFF2    = 0xFFF2U;      // Write + WriteNoRsp

static constexpr uint16_t UUID16_SVC_ELM_FFE0    = 0xFFE0U;      // HM-10 / LELink
static constexpr uint16_t UUID16_CHR_ELM_FFE1    = 0xFFE1U;      // Read + Write + WriteNoRsp + Notify

// 20.0-22.5 ms fast commercial BLE peripheral advertising interval (0.625 ms units; non-harmonic with 30 ms central scan hops)
static constexpr uint16_t ADV_ITVL_MIN           = 64U;
static constexpr uint16_t ADV_ITVL_MAX           = 80U;

static constexpr uint32_t BLE_OFF_DELAY_MS       = 150UL;
static constexpr uint32_t ADV_DISC_SETTLE_MS     = 150UL;
static constexpr uint32_t ADV_RETRY_BUSY_MS      = 250UL;
static constexpr uint32_t ELM_WRITE_ACK_GUARD_MS = 25UL;         // arduino-esp32 NimBLE #11938 write-ACK delay
static constexpr uint32_t ELM_CHUNK_INTERVAL_MS  = 15UL;
static constexpr uint32_t BLE_PAIRING_WINDOW_MS  = 60000UL;      // 60s wireless COBS pairing window
static constexpr uint32_t BLE_PARKED_SLEEP_MS    = 300000UL;     // 5-min silent CAN parked BLE auto-sleep

enum ActiveRole : uint8_t {
  ROLE_NONE = 0,
  ROLE_COBS = 1,
  ROLE_ELM  = 2,
};

portMUX_TYPE       s_state_mux              = portMUX_INITIALIZER_UNLOCKED;
portMUX_TYPE       s_elm_tx_mux             = portMUX_INITIALIZER_UNLOCKED;

GdBleConfig        s_cfg;
uint32_t           s_bound_host_id          = 0U;
uint32_t           s_bound_pc_id            = 0U;
bool               s_stack_started          = false;
bool               s_adv_configured         = false;

volatile bool      s_peer_connected         = false;             // Immune to BLEServer.cpp pre-increment race
volatile uint16_t  s_active_conn_handle     = NO_CONN;
volatile uint8_t   s_active_role            = ROLE_NONE;
volatile uint32_t  s_conn_started_ms        = 0U;
volatile uint16_t  s_peer_mtu               = 23U;
volatile bool      s_peer_mtu_negotiated    = false;
volatile bool      s_cobs_rx_seen           = false;
volatile bool      s_cobs_link_up           = false;
volatile bool      s_cobs_peer_authed       = false;
volatile uint32_t  s_pairing_tap_ms         = 0U;
uint32_t           s_last_bus_awake_ms      = 0U;
bool               s_parked_ble_asleep      = false;
volatile bool      s_elm_reset_needed       = false;
volatile uint16_t  s_pending_disc_handle    = NO_CONN;
volatile bool      s_raw_disable_pending    = false;
volatile bool      s_ble_rx_clear_pending   = false;

volatile uint32_t  s_last_elm_rx_write_ms   = 0U;
volatile uint32_t  s_last_elm_tx_chunk_ms   = 0U;

int8_t             s_last_rssi              = -50;
uint32_t           s_last_rssi_ms           = 0U;
volatile bool      s_usb_cobs_open          = false;
uint32_t           s_off_at_ms              = 0U;
volatile uint32_t  s_rearm_adv_at_ms        = 0U;
volatile bool      s_adv_launched           = false;
volatile bool      s_force_fresh_adv        = false;
uint32_t           s_last_idle_dbg_ms       = 0U;
uint32_t           s_last_idle_vbat_ms      = 0U;
uint16_t           s_cached_idle_vbat_mv    = 0U;
uint8_t            s_own_addr_type          = 0U;
char               s_own_addr_str[20]       = "00:00:00:00:00:00";
volatile uint32_t  s_cobs_notif_cnt         = 0UL;

esp_pm_lock_handle_t s_pm_no_ls_lock        = nullptr;
esp_pm_lock_handle_t s_pm_cpu_lock          = nullptr;
esp_pm_lock_handle_t s_pm_apb_lock          = nullptr;
#if defined(CONFIG_BT_NIMBLE_ENABLED) || defined(CONFIG_NIMBLE_ENABLED)
ble_gap_event_listener s_gap_diag_listener  = {};
bool                   s_gap_listener_reg   = false;
#endif

BLEServer         *s_server                 = nullptr;
BLECharacteristic *s_chr_elm_fff1           = nullptr;
BLECharacteristic *s_chr_elm_fff2           = nullptr;
BLECharacteristic *s_chr_elm_ffe1           = nullptr;
BLECharacteristic *s_chr_elm_notify_active  = nullptr;

BLECharacteristic *s_chr_cobs_rx            = nullptr;
BLECharacteristic *s_chr_cobs_tx            = nullptr;
BLECharacteristic *s_chr_cobs_caps          = nullptr;

volatile uint16_t  s_cobs_head = 0;
volatile uint16_t  s_cobs_tail = 0;
uint8_t            s_cobs_ring[COBS_RX_RING_SIZE];

volatile uint16_t  s_elm_head  = 0;
volatile uint16_t  s_elm_tail  = 0;
uint8_t            s_elm_ring[ELM_RX_RING_SIZE];

volatile uint16_t  s_elm_tx_head = 0;
volatile uint16_t  s_elm_tx_tail = 0;
uint8_t            s_elm_tx_ring[ELM_TX_RING_SIZE];

uint32_t nonzero_ms(uint32_t v) { return (v != 0U) ? v : 1U; }
bool time_reached(uint32_t now_ms, uint32_t target_ms) { return (int32_t)(now_ms - target_ms) >= 0; }

bool is_ble_pairing_window_open() {
  const uint32_t now_ms = millis();
  if (now_ms < BLE_PAIRING_WINDOW_MS) {
    return true;
  }
  const uint32_t tap_ms = s_pairing_tap_ms;
  return (tap_ms != 0U) && ((uint32_t)(now_ms - tap_ms) < BLE_PAIRING_WINDOW_MS);
}

// Zero-pollution BLE diagnostic logger: ONLY writes to USB-C Serial while USB host protocol is
// completely idle (PROTO_IDLE_DETECT, zero incoming PC bytes) so binary COBS/J2534/GVRET/SLCAN is never touched.
void ble_dbg_printf(const char *fmt, ...) {
#if !GD_BLE_SERIAL_DIAG
  (void)fmt;
  return;
#else
  if (s_usb_cobs_open || !gunkdong_is_usb_idle()) {
    return;
  }
  if (!Serial || Serial.availableForWrite() < 80) {
    return;
  }
  char body[176];
  va_list ap;
  va_start(ap, fmt);
  vsnprintf(body, sizeof(body), fmt, ap);
  va_end(ap);

  char line[216];
  const int n = snprintf(line, sizeof(line), "[C6-BLE +%lums] %s\r\n",
                         (unsigned long)millis(), body);
  if (n > 0) {
    const size_t to_write = ((size_t)n < sizeof(line)) ? (size_t)n : (sizeof(line) - 1U);
    if ((size_t)Serial.availableForWrite() >= to_write) {
      Serial.write((const uint8_t *)line, to_write);
    }
  }
#endif
}

void format_ascii_preview(const uint8_t *d, size_t n, char *out, size_t cap) {
  if (cap == 0U) return;
  size_t w = 0U;
  for (size_t i = 0U; i < n && (w + 4U) < cap; ++i) {
    const uint8_t c = d[i];
    if (c == '\r') {
      out[w++] = '\\';
      out[w++] = 'r';
    } else if (c == '\n') {
      out[w++] = '\\';
      out[w++] = 'n';
    } else if (c >= 0x20U && c <= 0x7EU) {
      out[w++] = (char)c;
    } else {
      w += (size_t)snprintf(&out[w], cap - w, "\\x%02X", c);
    }
  }
  out[w] = '\0';
}

#if defined(CONFIG_BT_NIMBLE_ENABLED) || defined(CONFIG_NIMBLE_ENABLED)
void format_ble_addr_le(const uint8_t val[6], char *out, size_t cap) {
  snprintf(out, cap, "%02X:%02X:%02X:%02X:%02X:%02X",
           val[5], val[4], val[3], val[2], val[1], val[0]);
}

void enforce_public_factory_identity() {
  uint8_t pub_le[6] = {0};
  if (ble_hs_id_copy_addr(BLE_ADDR_PUBLIC, pub_le, nullptr) == 0) {
    BLEDevice::setOwnAddrType(BLE_OWN_ADDR_PUBLIC);
    s_own_addr_type = BLE_OWN_ADDR_PUBLIC;
    format_ble_addr_le(pub_le, s_own_addr_str, sizeof(s_own_addr_str));
  } else {
    uint8_t mac_be[6] = {0};
    if (esp_read_mac(mac_be, ESP_MAC_BT) == ESP_OK) {
      snprintf(s_own_addr_str, sizeof(s_own_addr_str), "%02X:%02X:%02X:%02X:%02X:%02X",
               mac_be[0], mac_be[1], mac_be[2], mac_be[3], mac_be[4], mac_be[5]);
    }
  }
}

int on_raw_gap_event(struct ble_gap_event *event, void *arg) {
  (void)arg;
  if (event == nullptr) return 0;
  struct ble_gap_conn_desc desc;

  switch (event->type) {
    case BLE_GAP_EVENT_CONNECT: {
      if (event->connect.status == 0 &&
          ble_gap_conn_find(event->connect.conn_handle, &desc) == 0) {
        char peer_str[20];
        char our_str[20];
        format_ble_addr_le(desc.peer_ota_addr.val, peer_str, sizeof(peer_str));
        format_ble_addr_le(desc.our_ota_addr.val, our_str, sizeof(our_str));
        ble_dbg_printf("GAP CONNECT status=0 h=%u itvl=%u(%.2fms) lat=%u supTmo=%u(%ums) ownType=%u(%s) peerType=%u(%s)",
                       (unsigned)event->connect.conn_handle,
                       (unsigned)desc.conn_itvl, (double)desc.conn_itvl * 1.25,
                       (unsigned)desc.conn_latency,
                       (unsigned)desc.supervision_timeout, (unsigned)desc.supervision_timeout * 10U,
                       (unsigned)desc.our_ota_addr.type, our_str,
                       (unsigned)desc.peer_ota_addr.type, peer_str);
      } else {
        ble_dbg_printf("GAP CONNECT FAILED status=%d (0x%x) h=%u",
                       event->connect.status, (unsigned)event->connect.status,
                       (unsigned)event->connect.conn_handle);
      }
      break;
    }

    case BLE_GAP_EVENT_DISCONNECT: {
      char peer_str[20];
      format_ble_addr_le(event->disconnect.conn.peer_ota_addr.val, peer_str, sizeof(peer_str));
      ble_dbg_printf("GAP DISCONNECT reason=0x%03x (%d) h=%u peerType=%u(%s) role=%u",
                     (unsigned)event->disconnect.reason, event->disconnect.reason,
                     (unsigned)event->disconnect.conn.conn_handle,
                     (unsigned)event->disconnect.conn.peer_ota_addr.type, peer_str,
                     (unsigned)s_active_role);
      break;
    }

    case BLE_GAP_EVENT_CONN_UPDATE: {
      if (ble_gap_conn_find(event->conn_update.conn_handle, &desc) == 0) {
        ble_dbg_printf("GAP CONN_UPDATE status=%d h=%u itvl=%u(%.2fms) lat=%u supTmo=%u(%ums)",
                       event->conn_update.status, (unsigned)event->conn_update.conn_handle,
                       (unsigned)desc.conn_itvl, (double)desc.conn_itvl * 1.25,
                       (unsigned)desc.conn_latency,
                       (unsigned)desc.supervision_timeout, (unsigned)desc.supervision_timeout * 10U);
      } else {
        ble_dbg_printf("GAP CONN_UPDATE status=%d h=%u",
                       event->conn_update.status, (unsigned)event->conn_update.conn_handle);
      }
      break;
    }

    case BLE_GAP_EVENT_MTU:
      ble_dbg_printf("GAP MTU h=%u cid=%u mtu=%u",
                     (unsigned)event->mtu.conn_handle,
                     (unsigned)event->mtu.channel_id,
                     (unsigned)event->mtu.value);
      break;

    case BLE_GAP_EVENT_SUBSCRIBE:
      ble_dbg_printf("GAP SUBSCRIBE h=%u attr=%u reason=%u notify=%u->%u ind=%u->%u",
                     (unsigned)event->subscribe.conn_handle,
                     (unsigned)event->subscribe.attr_handle,
                     (unsigned)event->subscribe.reason,
                     (unsigned)event->subscribe.prev_notify,
                     (unsigned)event->subscribe.cur_notify,
                     (unsigned)event->subscribe.prev_indicate,
                     (unsigned)event->subscribe.cur_indicate);
      break;

    case BLE_GAP_EVENT_ENC_CHANGE:
      ble_dbg_printf("GAP ENC_CHANGE h=%u status=%d (0x%x)",
                     (unsigned)event->enc_change.conn_handle,
                     event->enc_change.status, (unsigned)event->enc_change.status);
      break;

    case BLE_GAP_EVENT_PHY_UPDATE_COMPLETE:
      ble_dbg_printf("GAP PHY_UPDATE status=%d h=%u txPhy=%u rxPhy=%u",
                     event->phy_updated.status,
                     (unsigned)event->phy_updated.conn_handle,
                     (unsigned)event->phy_updated.tx_phy,
                     (unsigned)event->phy_updated.rx_phy);
      break;

    case BLE_GAP_EVENT_ADV_COMPLETE:
      ble_dbg_printf("GAP ADV_COMPLETE reason=%d (0x%x)",
                     event->adv_complete.reason, (unsigned)event->adv_complete.reason);
      break;

    default:
      break;
  }
  return 0;
}
#endif

void disable_c6_ble_modem_sleep_and_lock_xtal() {
  // Keep 40 MHz main XTAL + 160 MHz CPU/APB permanently active (no 136 kHz RC drift / light sleep).
  // Do NOT override s_bt_lpclk_src before esp_bt_controller_init() so IDF uses native calibrated MAIN_XTAL divider.
  if (s_pm_no_ls_lock == nullptr) {
    if (esp_pm_lock_create(ESP_PM_NO_LIGHT_SLEEP, 0, "gd_ble_nls", &s_pm_no_ls_lock) == ESP_OK &&
        s_pm_no_ls_lock != nullptr) {
      (void)esp_pm_lock_acquire(s_pm_no_ls_lock);
    }
  }
  if (s_pm_cpu_lock == nullptr) {
    if (esp_pm_lock_create(ESP_PM_CPU_FREQ_MAX, 0, "gd_ble_cpu", &s_pm_cpu_lock) == ESP_OK &&
        s_pm_cpu_lock != nullptr) {
      (void)esp_pm_lock_acquire(s_pm_cpu_lock);
    }
  }
  if (s_pm_apb_lock == nullptr) {
    if (esp_pm_lock_create(ESP_PM_APB_FREQ_MAX, 0, "gd_ble_apb", &s_pm_apb_lock) == ESP_OK &&
        s_pm_apb_lock != nullptr) {
      (void)esp_pm_lock_acquire(s_pm_apb_lock);
    }
  }
}

bool is_link_connected() {
  if (!s_stack_started) return false;
  if (s_peer_connected) return true;
  return (s_server != nullptr && s_server->getConnectedCount() > 0U);
}

bool is_radio_advertising() {
  if (!s_stack_started) return false;
#if defined(CONFIG_BT_NIMBLE_ENABLED) || defined(CONFIG_NIMBLE_ENABLED)
  return ble_gap_adv_active() != 0;
#else
  return s_adv_launched;
#endif
}

bool has_any_nimble_ll_conn() {
  if (!s_stack_started) return false;
#if defined(CONFIG_BT_NIMBLE_ENABLED) || defined(CONFIG_NIMBLE_ENABLED)
  struct ble_gap_conn_desc d;
  for (uint16_t h = 0U; h < 4U; ++h) {
    if (ble_gap_conn_find(h, &d) == 0) {
      return true;
    }
  }
#endif
  return false;
}

bool is_conn_establishing_or_up() {
  return is_link_connected() || has_any_nimble_ll_conn();
}

bool s_ll_preconn_seen = false;

void clear_elm_tx_ring() {
  portENTER_CRITICAL(&s_elm_tx_mux);
  s_elm_tx_head = 0U;
  s_elm_tx_tail = 0U;
  portEXIT_CRITICAL(&s_elm_tx_mux);
}

void push_cobs_bytes(const uint8_t *buf, size_t len) {
  for (size_t i = 0; i < len; ++i) {
    const uint16_t next = (uint16_t)((s_cobs_head + 1U) % COBS_RX_RING_SIZE);
    if (next == s_cobs_tail) break;
    s_cobs_ring[s_cobs_head] = buf[i];
    s_cobs_head = next;
  }
  s_cobs_rx_seen = true;
}

void push_elm_rx_bytes(const uint8_t *buf, size_t len) {
  for (size_t i = 0; i < len; ++i) {
    const uint16_t next = (uint16_t)((s_elm_head + 1U) % ELM_RX_RING_SIZE);
    if (next == s_elm_tail) break;
    s_elm_ring[s_elm_head] = buf[i];
    s_elm_head = next;
  }
}

void format_dongle_ble_name() {
  uint8_t mac[6] = {0};
  if (esp_read_mac(mac, ESP_MAC_BT) != ESP_OK) {
    gunkdong_get_mac(mac);
  }
  snprintf(s_cfg.ble_name, sizeof(s_cfg.ble_name), "Gunk Dongle-%02X", mac[5]);
}

void refresh_caps_json() {
  if (s_chr_cobs_caps == nullptr) return;
  char js[192];
  snprintf(js, sizeof(js),
           "{\"dev\":\"%s\",\"fw\":\"%s\",\"mtu\":517,\"phy\":\"2M\",\"isotp\":4095,"
           "\"pbus\":1,\"ibus\":1,\"k1\":%u,\"k2\":%u,\"elm\":1}",
           s_cfg.ble_name,
           GUNKDONG_FW_VERSION_STR,
           gunkdong_kline_is_populated(7U, false) ? 1U : 0U,
           gunkdong_kline_is_populated(8U, false) ? 1U : 0U);
  s_chr_cobs_caps->setValue((const uint8_t *)js, strlen(js));
}

void wipe_all_bonds() {
  if (!s_stack_started) return;
#if defined(CONFIG_BT_NIMBLE_ENABLED) || defined(CONFIG_NIMBLE_ENABLED)
  (void)ble_store_clear();
#elif defined(CONFIG_BT_BLUEDROID_ENABLED) || defined(CONFIG_BLUEDROID_ENABLED)
  int dev_num = esp_ble_get_bond_device_num();
  if (dev_num > 0 && dev_num <= 32) {
    esp_ble_bond_dev_t list[32];
    if (esp_ble_get_bond_device_list(&dev_num, list) == ESP_OK) {
      for (int i = 0; i < dev_num; ++i) {
        esp_ble_remove_bond_device(list[i].bd_addr);
      }
    }
  }
#endif
}

void save_cfg_nvs() {
  Preferences prefs;
  if (prefs.begin("gd_ble", false)) {
    prefs.putUInt("magic", NVS_BLE_MAGIC);
    prefs.putUChar("en", s_cfg.ble_enabled);
    prefs.putUChar("rb", s_cfg.require_bonding);
    prefs.putUInt("bhid", s_bound_host_id);
    prefs.putUInt("pcid", s_bound_pc_id);
    prefs.end();
  }
}

BLECharacteristic *elm_notify_target_for(BLECharacteristic *pChr) {
  if (pChr == s_chr_elm_ffe1) return s_chr_elm_ffe1;
  if (pChr == s_chr_cobs_tx || pChr == s_chr_cobs_rx) return s_chr_cobs_tx;
  return s_chr_elm_fff1;
}

void stop_advertising_if_needed();

void service_pending_cobs_resets() {
  if (__atomic_exchange_n(&s_ble_rx_clear_pending, false, __ATOMIC_ACQ_REL)) {
    gunkdong_cobs_clear_ble_rx();
  }
  if (__atomic_exchange_n(&s_raw_disable_pending, false, __ATOMIC_ACQ_REL)) {
    gunkdong_cobs_disable_raw_stream();
  }
}

void on_peer_connected(uint16_t handle) {
  stop_advertising_if_needed();
  if (s_usb_cobs_open ||
      (s_peer_connected && s_active_conn_handle != NO_CONN && s_active_conn_handle != handle)) {
#if defined(CONFIG_BT_NIMBLE_ENABLED) || defined(CONFIG_NIMBLE_ENABLED)
    if (handle != NO_CONN) {
      (void)ble_gap_terminate(handle, BLE_ERR_REM_USER_CONN_TERM);
    }
#endif
    if (handle != NO_CONN && s_server != nullptr) {
      s_server->disconnect(handle);
    }
    return;
  }
  const uint32_t now = nonzero_ms(millis());
  s_ll_preconn_seen = false;
  portENTER_CRITICAL(&s_state_mux);
  s_peer_connected        = true;
  s_active_conn_handle    = handle;
  s_active_role           = ROLE_NONE;
  s_conn_started_ms       = now;
  s_peer_mtu              = 23U;
  s_peer_mtu_negotiated   = false;
  s_cobs_rx_seen          = false;
  s_cobs_peer_authed      = false;
  s_cobs_head             = 0U;
  s_cobs_tail             = 0U;
  s_adv_launched          = false;
  s_rearm_adv_at_ms       = 0U;
  s_force_fresh_adv       = false;
  s_chr_elm_notify_active = s_chr_elm_fff1;
  portEXIT_CRITICAL(&s_state_mux);
  __atomic_store_n(&s_ble_rx_clear_pending, true, __ATOMIC_RELEASE);
  __atomic_store_n(&s_raw_disable_pending, true, __ATOMIC_RELEASE);
  clear_elm_tx_ring();
  refresh_caps_json();
}

void on_peer_disconnected() {
  const uint32_t now = millis();
  bool was_cobs_up   = false;
  bool was_elm       = false;

  portENTER_CRITICAL(&s_state_mux);
  was_cobs_up             = s_cobs_link_up;
  was_elm                 = (s_active_role == ROLE_ELM);
  s_peer_connected        = false;
  s_active_conn_handle    = NO_CONN;
  s_active_role           = ROLE_NONE;
  s_conn_started_ms       = 0U;
  s_peer_mtu              = 23U;
  s_peer_mtu_negotiated   = false;
  s_cobs_rx_seen          = false;
  s_cobs_link_up          = false;
  s_cobs_peer_authed      = false;
  s_cobs_head             = 0U;
  s_cobs_tail             = 0U;
  s_elm_head              = 0U;
  s_elm_tail              = 0U;
  s_adv_launched          = false;
  if (was_elm) {
    s_elm_reset_needed = true;
  }
  if (!s_usb_cobs_open && s_cfg.ble_enabled != 0U && !s_parked_ble_asleep) {
    s_rearm_adv_at_ms = nonzero_ms(now + ADV_DISC_SETTLE_MS);
    s_force_fresh_adv = true;
  }
  portEXIT_CRITICAL(&s_state_mux);

  __atomic_store_n(&s_ble_rx_clear_pending, true, __ATOMIC_RELEASE);
  __atomic_store_n(&s_raw_disable_pending, true, __ATOMIC_RELEASE);
  gunkdong_fw_ota_on_link_drop((uint8_t)GD_COBS_SINK_BLE);
  clear_elm_tx_ring();
  if (was_cobs_up) {
    gdBlkxC6OnHostLinkChange(false);
  }
}

void on_elm_write(uint16_t handle, BLECharacteristic *notify_chr, const uint8_t *d, size_t n) {
  if (d == nullptr || n == 0U || s_usb_cobs_open) return;
  const uint32_t now = nonzero_ms(millis());
  bool drop_cobs = false;

  portENTER_CRITICAL(&s_state_mux);
  if (handle != NO_CONN) {
    s_active_conn_handle = handle;
    s_peer_connected     = true;
  }
  if (s_active_role != ROLE_ELM) {
    if (s_cobs_link_up) {
      s_cobs_link_up = false;
      drop_cobs      = true;
    }
    s_active_role      = ROLE_ELM;
    s_elm_reset_needed = true;
  }
  if (notify_chr != nullptr) {
    s_chr_elm_notify_active = notify_chr;
  }
  s_last_elm_rx_write_ms = now;
  portEXIT_CRITICAL(&s_state_mux);

  if (drop_cobs) {
    gdBlkxC6OnHostLinkChange(false);
  }
  push_elm_rx_bytes(d, n);
  gunkdong_led_pulse_ble();
  {
    char preview[64];
    format_ascii_preview(d, (n < 28U) ? n : 28U, preview, sizeof(preview));
    ble_dbg_printf("ELM RX (%uB): \"%s\"", (unsigned)n, preview);
  }
}

bool looks_like_ascii_elm_cmd(const uint8_t *d, size_t n) {
  size_t i = 0U;
  while (i < n && (d[i] == ' ' || d[i] == '\r' || d[i] == '\n')) ++i;
  if (i + 1U >= n) return false;
  for (size_t k = i; k < n; ++k) {
    if (d[k] == GD_COBS_MAGIC0 || d[k] == 0x00U) return false;
  }
  const uint8_t c0 = d[i];
  const uint8_t c1 = d[i + 1U];
  if ((c0 == 'A' || c0 == 'a') && (c1 == 'T' || c1 == 't')) return true;
  if ((c0 == 'S' || c0 == 's') && (c1 == 'T' || c1 == 't')) return true;
  if (c0 == '0' && (c1 >= '1' && c1 <= '9')) return true;
  return false;
}

void on_cobs_write(uint16_t handle, const uint8_t *d, size_t n) {
  if (d == nullptr || n == 0U || s_usb_cobs_open) return;

  // Fallback: if an OBD2 app selects Nordic UART 6E400001 and sends ASCII ELM327 commands
  if (s_active_role != ROLE_COBS && looks_like_ascii_elm_cmd(d, n)) {
    on_elm_write(handle, s_chr_cobs_tx, d, n);
    return;
  }

  bool notify_up = false;
  portENTER_CRITICAL(&s_state_mux);
  if (handle != NO_CONN) {
    s_active_conn_handle = handle;
    s_peer_connected     = true;
  }
  s_active_role = ROLE_COBS;
  if (!s_cobs_link_up) {
    s_cobs_link_up = true;
    notify_up      = true;
  }
  portEXIT_CRITICAL(&s_state_mux);

  if (notify_up) {
    gdBlkxC6OnHostLinkChange(true);
  }
  push_cobs_bytes(d, n);
  gunkdong_led_pulse_ble();
}

class GdServerCallbacks : public BLEServerCallbacks {
public:
#if defined(CONFIG_BT_NIMBLE_ENABLED) || defined(CONFIG_NIMBLE_ENABLED)
  void onConnect(BLEServer *pServer, ble_gap_conn_desc *desc) override {
    (void)pServer;
    // Stay 100% passive on connect: let Android / ESP32-P4 drive connection params & MTU without LL collisions
    on_peer_connected((desc != nullptr) ? desc->conn_handle : NO_CONN);
    if (desc != nullptr) {
      char peer_str[20];
      char our_str[20];
      format_ble_addr_le(desc->peer_ota_addr.val, peer_str, sizeof(peer_str));
      format_ble_addr_le(desc->our_ota_addr.val, our_str, sizeof(our_str));
      ble_dbg_printf("SRV CONNECT h=%u itvl=%u(%.2fms) lat=%u supTmo=%u(%ums) ownType=%u(%s) peerType=%u(%s)",
                     (unsigned)desc->conn_handle,
                     (unsigned)desc->conn_itvl, (double)desc->conn_itvl * 1.25,
                     (unsigned)desc->conn_latency,
                     (unsigned)desc->supervision_timeout, (unsigned)desc->supervision_timeout * 10U,
                     (unsigned)desc->our_ota_addr.type, our_str,
                     (unsigned)desc->peer_ota_addr.type, peer_str);
    }
  }

  void onDisconnect(BLEServer *pServer, ble_gap_conn_desc *desc) override {
    (void)pServer;
    if (desc != nullptr) {
      char peer_str[20];
      format_ble_addr_le(desc->peer_ota_addr.val, peer_str, sizeof(peer_str));
      ble_dbg_printf("SRV DISCONNECT h=%u peerType=%u(%s)",
                     (unsigned)desc->conn_handle, (unsigned)desc->peer_ota_addr.type, peer_str);
      if (s_peer_connected && s_active_conn_handle != NO_CONN &&
          desc->conn_handle != s_active_conn_handle) {
        return; // Secondary rejected handle finished terminating; keep primary session intact
      }
    }
    on_peer_disconnected();
  }

  void onMtuChanged(BLEServer *pServer, ble_gap_conn_desc *desc, uint16_t mtu) override {
    (void)pServer;
    if (mtu > 23U) {
      s_peer_mtu            = mtu;
      s_peer_mtu_negotiated = true;
    }
    ble_dbg_printf("SRV MTU h=%u mtu=%u",
                   (unsigned)((desc != nullptr) ? desc->conn_handle : 0U), (unsigned)mtu);
  }
#else
  void onConnect(BLEServer *pServer) override {
    on_peer_connected((pServer != nullptr) ? pServer->getConnId() : 0U);
  }
  void onDisconnect(BLEServer *pServer) override {
    (void)pServer;
    on_peer_disconnected();
  }
#endif
};

class GdCobsRxCallbacks : public BLECharacteristicCallbacks {
public:
#if defined(CONFIG_BT_NIMBLE_ENABLED) || defined(CONFIG_NIMBLE_ENABLED)
  void onWrite(BLECharacteristic *pChr, ble_gap_conn_desc *desc) override {
    if (pChr == nullptr) return;
    on_cobs_write((desc != nullptr) ? desc->conn_handle : NO_CONN, pChr->getData(), pChr->getLength());
  }
#else
  void onWrite(BLECharacteristic *pChr) override {
    if (pChr == nullptr) return;
    on_cobs_write(s_active_conn_handle, pChr->getData(), pChr->getLength());
  }
#endif
};

class GdElmCallbacks : public BLECharacteristicCallbacks {
public:
#if defined(CONFIG_BT_NIMBLE_ENABLED) || defined(CONFIG_NIMBLE_ENABLED)
  void onWrite(BLECharacteristic *pChr, ble_gap_conn_desc *desc) override {
    if (pChr == nullptr) return;
    on_elm_write((desc != nullptr) ? desc->conn_handle : NO_CONN,
                 elm_notify_target_for(pChr), pChr->getData(), pChr->getLength());
  }

  void onSubscribe(BLECharacteristic *pChr, ble_gap_conn_desc *desc, uint16_t subValue) override {
    if (pChr == nullptr || subValue == 0U || s_usb_cobs_open) return;
    portENTER_CRITICAL(&s_state_mux);
    if (desc != nullptr) {
      s_active_conn_handle = desc->conn_handle;
      s_peer_connected     = true;
    }
    if (s_active_role == ROLE_NONE) {
      s_active_role      = ROLE_ELM;
      s_elm_reset_needed = true;
    }
    s_chr_elm_notify_active = elm_notify_target_for(pChr);
    portEXIT_CRITICAL(&s_state_mux);
  }
#else
  void onWrite(BLECharacteristic *pChr) override {
    if (pChr == nullptr) return;
    on_elm_write(s_active_conn_handle, elm_notify_target_for(pChr), pChr->getData(), pChr->getLength());
  }
#endif
};

GdServerCallbacks s_srv_cb;
GdCobsRxCallbacks s_cobs_cb;
GdElmCallbacks    s_elm_cb;

void stop_advertising_if_needed() {
  if (!s_stack_started) return;
  if (s_adv_launched || is_radio_advertising()) {
    BLEDevice::stopAdvertising();
  }
  s_adv_launched = false;
}

bool configure_raw_advertising(BLEAdvertising *adv) {
  if (adv == nullptr) return false;

  // Validated <= 31-byte Primary Advertisement (exact 25 B for "Gunk Dongle-XX"):
  //   [0..2]  Flags (3 B): 0x02, 0x01, 0x06 (LE General Discoverable | BR/EDR Not Supported)
  //   [3..8]  Complete 16-bit Service UUIDs (6 B): 0xFFF0, 0xFFE0
  //   [9..24] Complete Local Name (16 B): "Gunk Dongle-XX"
  uint8_t adv_raw[31];
  size_t  adv_len = 0U;

  adv_raw[adv_len++] = 0x02U;
  adv_raw[adv_len++] = 0x01U;
  adv_raw[adv_len++] = 0x06U;

  adv_raw[adv_len++] = 0x05U;
  adv_raw[adv_len++] = 0x03U;
  adv_raw[adv_len++] = (uint8_t)(UUID16_SVC_ELM_FFF0 & 0xFFU);
  adv_raw[adv_len++] = (uint8_t)((UUID16_SVC_ELM_FFF0 >> 8) & 0xFFU);
  adv_raw[adv_len++] = (uint8_t)(UUID16_SVC_ELM_FFE0 & 0xFFU);
  adv_raw[adv_len++] = (uint8_t)((UUID16_SVC_ELM_FFE0 >> 8) & 0xFFU);

  size_t name_len = strlen(s_cfg.ble_name);
  const size_t max_name = sizeof(adv_raw) - adv_len - 2U; // 20 B max; "Gunk Dongle-XX" is 14 B
  if (name_len > max_name) {
    name_len = max_name;
  }
  adv_raw[adv_len++] = (uint8_t)(1U + name_len);
  adv_raw[adv_len++] = 0x09U;
  memcpy(&adv_raw[adv_len], s_cfg.ble_name, name_len);
  adv_len += name_len;

  // Validated <= 31-byte Scan Response (exact 18 B):
  //   Complete 128-bit Service UUID 6E400001-B5A3-F393-E0A9-E50E24DCCA9E (little-endian)
  static const uint8_t rsp_raw[18] = {
    0x11U, 0x07U,
    0x9EU, 0xCAU, 0xDCU, 0x24U, 0x0EU, 0xE5U, 0xA9U, 0xE0U,
    0x93U, 0xF3U, 0xA3U, 0xB5U, 0x01U, 0x00U, 0x40U, 0x6EU
  };

  BLEAdvertisementData adv_data;
  adv_data.addData(reinterpret_cast<char *>(adv_raw), adv_len);

  BLEAdvertisementData scan_rsp;
  scan_rsp.addData(reinterpret_cast<char *>(const_cast<uint8_t *>(rsp_raw)), sizeof(rsp_raw));

  adv->setScanResponse(true);
  adv->setScanFilter(false, false);
  adv->setMinInterval(ADV_ITVL_MIN);
  adv->setMaxInterval(ADV_ITVL_MAX);

  // Set BOTH custom primary adv data AND custom scan response data so NimBLE BLEAdvertising::start()
  // never invokes ble_gap_adv_set_fields() name-truncation or BLE_HS_EMSGSIZE overflow paths.
  const bool adv_ok = adv->setAdvertisementData(adv_data);
  const bool rsp_ok = adv->setScanResponseData(scan_rsp);
#if defined(CONFIG_BT_NIMBLE_ENABLED) || defined(CONFIG_NIMBLE_ENABLED)
  // CRITICAL for CONFIG_BT_NIMBLE_ENABLE_CONN_REATTEMPT=1: ble_gap_slave_adv_reattempt() in libbt.a
  // calls ble_gap_adv_set_fields(&ble_gap_vars.adv_fields). Populate ble_gap_vars.adv_fields with
  // permanent static pointers so any LL 0x23e adv-reattempt preserves the exact 25 B "Gunk Dongle-XX"
  // packet instead of wiping the advertisement to 0 bytes!
  static const ble_uuid16_t s_static_uuids16[2] = {
    BLE_UUID16_INIT(UUID16_SVC_ELM_FFF0),
    BLE_UUID16_INIT(UUID16_SVC_ELM_FFE0)
  };
  struct ble_hs_adv_fields fields;
  memset(&fields, 0, sizeof(fields));
  fields.flags                = (BLE_HS_ADV_F_DISC_GEN | BLE_HS_ADV_F_BREDR_UNSUP);
  fields.uuids16              = s_static_uuids16;
  fields.num_uuids16          = 2U;
  fields.uuids16_is_complete  = 1U;
  fields.name                 = reinterpret_cast<const uint8_t *>(s_cfg.ble_name);
  fields.name_len             = static_cast<uint8_t>(name_len);
  fields.name_is_complete     = 1U;
  (void)ble_gap_adv_set_fields(&fields);
#endif
  return adv_ok && rsp_ok;
}

void ensure_advertising_started() {
  if (!s_stack_started || !s_cfg.ble_enabled || s_usb_cobs_open || s_parked_ble_asleep ||
      is_conn_establishing_or_up()) {
    return;
  }
#if defined(CONFIG_BT_NIMBLE_ENABLED) || defined(CONFIG_NIMBLE_ENABLED)
  if (!BLEDevice::getInitialized() || !ble_hs_synced()) {
    s_rearm_adv_at_ms = nonzero_ms(millis() + 100UL);
    return;
  }
#endif
  BLEAdvertising *adv = BLEDevice::getAdvertising();
  if (adv == nullptr) return;

  if (!is_radio_advertising()) {
#if defined(CONFIG_BT_NIMBLE_ENABLED) || defined(CONFIG_NIMBLE_ENABLED)
    // Re-assert BLE_OWN_ADDR_PUBLIC right before every ble_gap_adv_start() in case NimBLE onSync()
    // ran asynchronously after a host reset under CONFIG_BT_NIMBLE_HS_PVCY=1.
    {
      const uint8_t ar_dis = 0U;
      (void)ble_hs_hci_cmd_tx((uint16_t)((0x08U << 10U) | 0x002DU), &ar_dis, 1U, nullptr, 0);
    }
    enforce_public_factory_identity();
#endif
    if (!configure_raw_advertising(adv)) {
      s_adv_configured  = false;
      s_adv_launched    = false;
      s_rearm_adv_at_ms = nonzero_ms(millis() + ADV_RETRY_BUSY_MS);
      ble_dbg_printf("ADV config failed -> retry in %lums", (unsigned long)ADV_RETRY_BUSY_MS);
      return;
    }
    s_adv_configured = true;
    const bool ok = adv->start();
    if (ok && is_radio_advertising()) {
      s_adv_launched = true;
      ble_dbg_printf("ADV started name=\"%s\" ownAddrType=%u addr=%s pwr=%ddBm chMap=0x07",
                     s_cfg.ble_name, (unsigned)s_own_addr_type, s_own_addr_str,
                     BLEDevice::getPower(ESP_BLE_PWR_TYPE_ADV));
    } else {
      s_adv_launched    = false;
      s_rearm_adv_at_ms = nonzero_ms(millis() + ADV_RETRY_BUSY_MS);
      ble_dbg_printf("ADV start busy (ok=%d active=%d) -> retry in %lums",
                     ok ? 1 : 0, is_radio_advertising() ? 1 : 0, (unsigned long)ADV_RETRY_BUSY_MS);
    }
  } else {
    s_adv_launched = true;
  }
}

void start_ble_stack(bool purge_bonds_after_sync) {
  if (s_stack_started || !s_cfg.ble_enabled) return;

  format_dongle_ble_name();
  disable_c6_ble_modem_sleep_and_lock_xtal();
  // Always erase cached partial NVS RF PHY cal before BLE init so ESP32-C6 runs PHY_RF_CAL_FULL
  // (fresh TX/RX I/Q, DC-offset, and PLL TX->RX turnaround calibration at current supply/temp).
  const esp_err_t phy_erase_rc = esp_phy_erase_cal_data_in_nvs();
  (void)phy_erase_rc;

  // NEVER pre-call esp_bt_controller_init() before BLEDevice::init() (nimble_port_init() skips
  // esp_nimble_init() if controller status != IDLE!) and NEVER call esp_iface_mac_addr_set(..., ESP_MAC_BT).
  BLEDevice::init(s_cfg.ble_name);
  (void)esp_coex_preference_set(ESP_COEX_PREFER_BT);
  int      vs_sca_rc  = -1;
  uint16_t vs_sca_ppm = 0U;
  int      ar_dis_rc  = -1;
  int      rl_clr_rc  = -1;
  int      wl_clr_rc  = -1;
#if defined(CONFIG_BT_NIMBLE_ENABLED) || defined(CONFIG_NIMBLE_ENABLED)
  {
    const uint32_t t0 = millis();
    while ((!BLEDevice::getInitialized() || !ble_hs_synced()) &&
           (uint32_t)(millis() - t0) < 1500UL) {
      delay(10);
    }
    // Let BLEDevice::onSync() finish its ble_hs_util_ensure_addr(1) / privacy setup before overriding
    delay(50);
    if (ble_hs_synced()) {
      if (ble_gap_adv_active()) {
        (void)ble_gap_adv_stop();
      }
      (void)ble_store_clear();
      const uint8_t ar_dis = 0U;
      ar_dis_rc = ble_hs_hci_cmd_tx((uint16_t)((0x08U << 10U) | 0x002DU), &ar_dis, 1U, nullptr, 0);
      rl_clr_rc = ble_hs_hci_cmd_tx((uint16_t)((0x08U << 10U) | 0x0029U), nullptr, 0U, nullptr, 0);
      wl_clr_rc = ble_hs_hci_cmd_tx((uint16_t)((0x08U << 10U) | 0x0010U), nullptr, 0U, nullptr, 0);
      enforce_public_factory_identity();

      static constexpr uint16_t kVsSetConstPeerScaOcf = 0x0118U;
      static constexpr uint16_t kTargetPeerScaPpm     = 1000U;
      winWiden_stack_enableSetConstPeerScaVsCmd(true);
      const uint8_t sca_le[2] = {
        (uint8_t)(kTargetPeerScaPpm & 0xFFU),
        (uint8_t)((kTargetPeerScaPpm >> 8U) & 0xFFU)
      };
      vs_sca_rc  = ble_hs_hci_send_vs_cmd(kVsSetConstPeerScaOcf,
                                          sca_le, sizeof(sca_le), nullptr, 0);
      vs_sca_ppm = r_ble_ll_customize_peer_sca_get();
    }
    if (!s_gap_listener_reg) {
      if (ble_gap_event_listener_register(&s_gap_diag_listener, on_raw_gap_event, nullptr) == 0) {
        s_gap_listener_reg = true;
      }
    }
  }
#endif
  BLEDevice::setPower(ESP_PWR_LVL_P3, ESP_BLE_PWR_TYPE_DEFAULT);
  BLEDevice::setPower(ESP_PWR_LVL_P3, ESP_BLE_PWR_TYPE_ADV);
  BLEDevice::setPower(ESP_PWR_LVL_P3, ESP_BLE_PWR_TYPE_SCAN);
  BLEDevice::setPower(ESP_PWR_LVL_P3, ESP_BLE_PWR_TYPE_CONN_HDL0);
  BLEDevice::setPower(ESP_PWR_LVL_P3, ESP_BLE_PWR_TYPE_CONN_HDL1);
  BLEDevice::setPower(ESP_PWR_LVL_P3, ESP_BLE_PWR_TYPE_CONN_HDL2);
  BLEDevice::setMTU(517U);
  s_stack_started = true;
  if (purge_bonds_after_sync) {
    wipe_all_bonds();
  }
  ble_dbg_printf("INIT name=\"%s\" ownType=%u addr=%s arDis=%d rlClr=%d wlClr=%d pwr=%ddBm sca=%uppm(%d)",
                 s_cfg.ble_name, (unsigned)s_own_addr_type, s_own_addr_str,
                 ar_dis_rc, rl_clr_rc, wl_clr_rc,
                 BLEDevice::getPower(ESP_BLE_PWR_TYPE_ADV),
                 (unsigned)vs_sca_ppm, vs_sca_rc);

  s_server = BLEDevice::createServer();
  s_server->setCallbacks(&s_srv_cb);
  s_server->advertiseOnDisconnect(false);

  const uint32_t write_props = BLECharacteristic::PROPERTY_WRITE |
                               BLECharacteristic::PROPERTY_WRITE_NR;

  // 1. Veepeak / Car Scanner Primary BLE 4.0+ Service 0xFFF0
  BLEService *elm_fff0_svc = s_server->createService(BLEUUID(UUID16_SVC_ELM_FFF0), 16U);
  s_chr_elm_fff1 = elm_fff0_svc->createCharacteristic(
      BLEUUID(UUID16_CHR_ELM_FFF1),
      BLECharacteristic::PROPERTY_READ | BLECharacteristic::PROPERTY_NOTIFY);
  s_chr_elm_fff1->setValue(">");
  s_chr_elm_fff1->setCallbacks(&s_elm_cb);
#if defined(CONFIG_BT_BLUEDROID_ENABLED) || defined(CONFIG_BLUEDROID_ENABLED)
  s_chr_elm_fff1->addDescriptor(new BLE2902());
#endif
  s_chr_elm_fff2 = elm_fff0_svc->createCharacteristic(BLEUUID(UUID16_CHR_ELM_FFF2), write_props);
  s_chr_elm_fff2->setCallbacks(&s_elm_cb);
  elm_fff0_svc->start();

  // 2. HM-10 / LELink Service 0xFFE0
  BLEService *elm_ffe0_svc = s_server->createService(BLEUUID(UUID16_SVC_ELM_FFE0), 16U);
  s_chr_elm_ffe1 = elm_ffe0_svc->createCharacteristic(
      BLEUUID(UUID16_CHR_ELM_FFE1),
      BLECharacteristic::PROPERTY_READ | write_props | BLECharacteristic::PROPERTY_NOTIFY);
  s_chr_elm_ffe1->setValue(">");
  s_chr_elm_ffe1->setCallbacks(&s_elm_cb);
#if defined(CONFIG_BT_BLUEDROID_ENABLED) || defined(CONFIG_BLUEDROID_ENABLED)
  s_chr_elm_ffe1->addDescriptor(new BLE2902());
#endif
  elm_ffe0_svc->start();

  // 3. GunkDiag Native COBS + NUS ASCII ELM327 Fallback Service 6E400001-...
  BLEService *cobs_svc = s_server->createService(BLEUUID(GD_BLE_SVC_COBS_UUID), 20U);
  s_chr_cobs_rx = cobs_svc->createCharacteristic(GD_BLE_CHR_COBS_RX_UUID, write_props);
  s_chr_cobs_rx->setCallbacks(&s_cobs_cb);

  s_chr_cobs_tx = cobs_svc->createCharacteristic(GD_BLE_CHR_COBS_TX_UUID,
                                                 BLECharacteristic::PROPERTY_NOTIFY);
  s_chr_cobs_tx->setValue(">");
#if defined(CONFIG_BT_BLUEDROID_ENABLED) || defined(CONFIG_BLUEDROID_ENABLED)
  s_chr_cobs_tx->addDescriptor(new BLE2902());
#endif

  s_chr_cobs_caps = cobs_svc->createCharacteristic(GD_BLE_CHR_COBS_CAPS_UUID,
                                                   BLECharacteristic::PROPERTY_READ);
  refresh_caps_json();
  cobs_svc->start();

  s_chr_elm_notify_active = s_chr_elm_fff1;
  s_server->start();

  s_adv_configured  = false;
  s_adv_launched    = false;
  s_rearm_adv_at_ms = 0U;
  if (!s_usb_cobs_open) {
    ensure_advertising_started();
  }
}

void notify_cobs_chunked(const uint8_t *data, size_t len) {
  const uint16_t h = s_active_conn_handle;
  if (h == NO_CONN || s_active_role != ROLE_COBS || !is_link_connected() ||
      s_chr_cobs_tx == nullptr || data == nullptr || len == 0U) {
    return;
  }

  const uint16_t mtu = gunkdong_ble_get_peer_mtu();
  uint16_t max_chunk = (mtu > 23U) ? (uint16_t)(mtu - 3U) : 20U;
  if (max_chunk > 508U) max_chunk = 508U;

  size_t off = 0U;
  while (off < len) {
    const size_t n = ((len - off) > max_chunk) ? max_chunk : (len - off);
    s_chr_cobs_tx->setValue(data + off, n);
    s_chr_cobs_tx->notify();
    __atomic_fetch_add(&s_cobs_notif_cnt, 1UL, __ATOMIC_RELAXED);
    off += n;
    if (off < len) {
      delay(4);
    }
  }
}

void service_elm_tx_drain(uint32_t now_ms) {
  if (s_active_conn_handle == NO_CONN || s_active_role != ROLE_ELM ||
      s_usb_cobs_open || !is_link_connected()) {
    return;
  }
  if (s_elm_tx_tail == s_elm_tx_head) return;

  const uint32_t last_rx = s_last_elm_rx_write_ms;
  if (last_rx != 0U && (uint32_t)(now_ms - last_rx) < ELM_WRITE_ACK_GUARD_MS) {
    return;
  }
  if (s_last_elm_tx_chunk_ms != 0U && (uint32_t)(now_ms - s_last_elm_tx_chunk_ms) < ELM_CHUNK_INTERVAL_MS) {
    return;
  }

  uint16_t elm_chunk_max = 20U;
  if (s_peer_mtu_negotiated && s_peer_mtu > 23U) {
    const uint16_t m = (uint16_t)(s_peer_mtu - 3U);
    elm_chunk_max = (m < 180U) ? m : 180U;
  }

  uint8_t chunk[180];
  size_t  n = 0U;
  portENTER_CRITICAL(&s_elm_tx_mux);
  while (s_elm_tx_tail != s_elm_tx_head && n < elm_chunk_max) {
    chunk[n++]    = s_elm_tx_ring[s_elm_tx_tail];
    s_elm_tx_tail = (uint16_t)((s_elm_tx_tail + 1U) % ELM_TX_RING_SIZE);
  }
  portEXIT_CRITICAL(&s_elm_tx_mux);

  if (n == 0U) return;

  BLECharacteristic *chr = (s_chr_elm_notify_active != nullptr)
                               ? s_chr_elm_notify_active
                               : s_chr_elm_fff1;
  if (chr != nullptr) {
    chr->setValue(chunk, n);
    chr->notify();
    s_last_elm_tx_chunk_ms = nonzero_ms(millis());
    gunkdong_led_pulse_ble();
    {
      char preview[64];
      format_ascii_preview(chunk, (n < 28U) ? n : 28U, preview, sizeof(preview));
      ble_dbg_printf("ELM TX (%uB): \"%s\"", (unsigned)n, preview);
    }
  }
}

} // namespace

void gunkdong_ble_init() {
  memset(&s_cfg, 0, sizeof(s_cfg));
  s_cfg.ble_enabled     = 1U;
  s_cfg.elm_ble_mode    = 1U;
  s_cfg.require_bonding = 0U;
  s_cfg.clear_bonds     = 0U;
  s_cfg.passkey         = 0U;
  s_bound_host_id       = 0U;
  s_peer_connected      = false;
  s_active_conn_handle  = NO_CONN;
  s_active_role         = ROLE_NONE;
  s_cobs_peer_authed    = false;
  s_pairing_tap_ms      = 0U;
  s_last_bus_awake_ms   = nonzero_ms(millis());
  s_parked_ble_asleep   = false;
  format_dongle_ble_name();
  // Sample VBAT once before BLE radio starts so 3s idle logs never trigger SAR_ADC/REGI2C locks during CONNECT_IND
  s_cached_idle_vbat_mv = gunkdong_peek_vbat_mv();
  s_last_idle_vbat_ms   = nonzero_ms(millis());

  bool wipe_bonds_once = false;
  Preferences prefs;
  if (prefs.begin("gd_ble", true)) {
    const uint32_t magic = prefs.getUInt("magic", 0U);
    if (magic == NVS_BLE_MAGIC) {
      s_cfg.ble_enabled  = prefs.getUChar("en", 1U) ? 1U : 0U;
      s_cfg.elm_ble_mode = s_cfg.ble_enabled;
      s_bound_host_id    = prefs.getUInt("bhid", 0U);
      s_bound_pc_id      = prefs.getUInt("pcid", 0U);
    } else {
      s_cfg.ble_enabled  = prefs.getUChar("en", 1U) ? 1U : 0U;
      s_cfg.elm_ble_mode = s_cfg.ble_enabled;
      s_bound_host_id    = prefs.getUInt("bhid", 0U);
      s_bound_pc_id      = prefs.getUInt("pcid", 0U);
      wipe_bonds_once    = true;
    }
    prefs.end();
  }

  if (s_cfg.ble_enabled) {
    start_ble_stack(wipe_bonds_once);
  }
  if (wipe_bonds_once) {
    save_cfg_nvs();
  }
}

void gunkdong_ble_get_config(GdBleConfig &out_cfg) {
  const bool is_conn    = is_link_connected();
  out_cfg               = s_cfg;
  out_cfg.elm_ble_mode  = s_cfg.ble_enabled ? 1U : 0U;
  out_cfg.passkey       = s_bound_host_id;
  out_cfg.clear_bonds   = 0U;
  out_cfg.ble_connected = is_conn ? 1U : 0U;
  out_cfg.ble_rssi      = is_conn ? s_last_rssi : 0;
}

bool gunkdong_ble_set_config(const GdBleConfig &cfg, bool save_nvs, bool from_usb) {
  const uint8_t clear_mode = cfg.clear_bonds;
  const bool want_bind = (cfg.require_bonding == GD_BLE_BIND_HOST_REQ);

  if (!from_usb) {
    if (!gunkdong_ble_cobs_peer_authorized()) {
      if (want_bind && cfg.passkey != 0U && clear_mode == 0U &&
          s_bound_host_id == 0U && is_ble_pairing_window_open()) {
        gunkdong_ble_cobs_try_auth(cfg.passkey, false);
      }
      if (!gunkdong_ble_cobs_peer_authorized()) {
        return false;
      }
    }
    // Wireless BLE cannot unbind (clear_mode == 1) or hijack an already-bound handheld ID
    if (clear_mode == 1U) {
      return false;
    }
    if (want_bind && cfg.passkey != 0U && s_bound_host_id != 0U && cfg.passkey != s_bound_host_id) {
      return false;
    }
  } else {
    if (want_bind && cfg.passkey != 0U) {
      s_bound_host_id = cfg.passkey;
    }
  }

  const bool was_enabled = (s_cfg.ble_enabled != 0U);
  s_cfg.ble_enabled     = cfg.ble_enabled ? 1U : 0U;
  s_cfg.elm_ble_mode    = s_cfg.ble_enabled;
  s_cfg.require_bonding = 0U;
  s_cfg.clear_bonds     = 0U;

  if (clear_mode == 1U && from_usb) {
    s_bound_host_id    = 0U;
    s_cobs_peer_authed = false;
  } else if (clear_mode == 2U) {
    wipe_all_bonds();
    clear_elm_tx_ring();
    portENTER_CRITICAL(&s_state_mux);
    if (s_active_role == ROLE_ELM && s_active_conn_handle != NO_CONN) {
      s_pending_disc_handle = s_active_conn_handle;
    }
    portEXIT_CRITICAL(&s_state_mux);
  }

  if (save_nvs) {
    save_cfg_nvs();
  }

  if (s_cfg.ble_enabled) {
    s_off_at_ms = 0U;
    if (!s_stack_started) {
      start_ble_stack(true);
    } else {
      refresh_caps_json();
      if (!s_usb_cobs_open && !is_link_connected()) {
        s_rearm_adv_at_ms = nonzero_ms(millis() + 50UL);
      }
    }
  } else if (was_enabled && s_stack_started) {
    s_off_at_ms = nonzero_ms(millis() + BLE_OFF_DELAY_MS);
  }
  return true;
}

void gunkdong_ble_factory_reset() {
  s_cfg.ble_enabled     = 1U;
  s_cfg.elm_ble_mode    = 1U;
  s_cfg.require_bonding = 0U;
  s_cfg.clear_bonds     = 0U;
  s_cfg.passkey         = 0U;
  s_bound_host_id       = 0U;
  s_bound_pc_id         = 0U;
  s_cobs_peer_authed    = false;
  s_parked_ble_asleep   = false;
  s_last_bus_awake_ms   = nonzero_ms(millis());
  s_off_at_ms           = 0U;

  wipe_all_bonds();
  clear_elm_tx_ring();

  Preferences prefs;
  if (prefs.begin("gd_ble", false)) {
    prefs.clear();
    prefs.putUInt("magic", NVS_BLE_MAGIC);
    prefs.putUChar("en", 1U);
    prefs.putUChar("rb", 0U);
    prefs.putUInt("bhid", 0U);
    prefs.putUInt("pcid", 0U);
    prefs.end();
  }
}

bool gunkdong_ble_is_connected() {
  return is_link_connected();
}

bool gunkdong_ble_is_cobs_connected() {
  return is_link_connected() && (s_active_role == ROLE_COBS);
}

bool gunkdong_ble_is_elm_phone_connected() {
  return !s_usb_cobs_open && is_link_connected() && (s_active_role == ROLE_ELM);
}

bool gunkdong_ble_is_cobs_active() {
  return gunkdong_ble_is_cobs_connected() && s_cobs_rx_seen;
}

bool gunkdong_ble_is_elm_active() {
  return gunkdong_ble_is_elm_phone_connected();
}

int8_t gunkdong_ble_get_rssi() {
  return is_link_connected() ? s_last_rssi : 0;
}

uint16_t gunkdong_ble_get_peer_mtu() {
  const uint16_t h = s_active_conn_handle;
  if (h == NO_CONN || !is_link_connected()) {
    return 23U;
  }
  uint16_t mtu = s_peer_mtu;
  if (s_server != nullptr) {
    const uint16_t sm = s_server->getPeerMTU(h);
    if (sm > mtu) {
      s_peer_mtu = sm;
      mtu        = sm;
    }
  }
  return (mtu >= 23U) ? mtu : 23U;
}

uint32_t gunkdong_ble_get_bound_host_id() {
  return s_bound_host_id;
}

bool gunkdong_ble_cobs_peer_authorized() {
  return is_link_connected() && (s_active_role == ROLE_COBS) && s_cobs_peer_authed;
}

void gunkdong_ble_cobs_try_auth(uint32_t host_bind_id, bool from_usb) {
  if (host_bind_id == 0U) {
    return;
  }
  // Physical USB-C cable is always trusted and updates/persists s_bound_host_id in NVS "gd_ble"
  if (from_usb) {
    if (s_bound_host_id != host_bind_id) {
      s_bound_host_id = host_bind_id;
      save_cfg_nvs();
    }
    return;
  }
  // Wireless BLE (ROLE_COBS): authorize if matching saved P4 ID or saved PC ID, OR first-time bind inside 60s window
  if ((s_bound_host_id != 0U && host_bind_id == s_bound_host_id) ||
      (s_bound_pc_id != 0U && host_bind_id == s_bound_pc_id)) {
    s_cobs_peer_authed = true;
    return;
  }
  if (s_bound_host_id == 0U && is_ble_pairing_window_open()) {
    s_bound_host_id = host_bind_id;
    save_cfg_nvs();
    s_cobs_peer_authed = true;
  }
}

void gunkdong_ble_cobs_try_suite_auth(uint32_t host_bind_id, uint32_t suite_magic, bool from_usb) {
  if (host_bind_id == 0U || suite_magic != GD_HELLO_SUITE_AUTH_MAGIC) {
    gunkdong_ble_cobs_try_auth(host_bind_id, from_usb);
    return;
  }
  // Physical USB-C is always trusted to bind or update the dedicated Windows Suite PC slot
  if (from_usb) {
    if (s_bound_pc_id != host_bind_id) {
      s_bound_pc_id = host_bind_id;
      save_cfg_nvs();
    }
    return;
  }
  // Wireless BLE TOFU Suite Binding: authorize existing bound PC ID, or claim when s_bound_pc_id == 0
  // (unclaimed dongle) or during an explicit 60s pairing window; reject mismatched BLE host_bind_id.
  if (s_bound_pc_id != 0U && host_bind_id == s_bound_pc_id) {
    s_cobs_peer_authed = true;
    return;
  }
  if (s_bound_pc_id == 0U || is_ble_pairing_window_open()) {
    s_bound_pc_id = host_bind_id;
    save_cfg_nvs();
    s_cobs_peer_authed = true;
  }
}

void gunkdong_ble_force_disconnect() {
  s_usb_cobs_open = true;
  s_rearm_adv_at_ms = 0U;
  portENTER_CRITICAL(&s_state_mux);
  s_cobs_head = 0U;
  s_cobs_tail = 0U;
  s_elm_head  = 0U;
  s_elm_tail  = 0U;
  portEXIT_CRITICAL(&s_state_mux);
  gunkdong_cobs_clear_ble_rx();
  gunkdong_cobs_disable_raw_stream();
  stop_advertising_if_needed();
  if (!s_stack_started) {
    return;
  }
  uint16_t h = NO_CONN;
  bool had_peer = false;
  portENTER_CRITICAL(&s_state_mux);
  h = s_active_conn_handle;
  had_peer = s_peer_connected || (h != NO_CONN);
  s_pending_disc_handle = NO_CONN;
  portEXIT_CRITICAL(&s_state_mux);

#if defined(CONFIG_BT_NIMBLE_ENABLED) || defined(CONFIG_NIMBLE_ENABLED)
  struct ble_gap_conn_desc d;
  for (uint16_t ch = 0U; ch < 4U; ++ch) {
    if (ble_gap_conn_find(ch, &d) == 0) {
      (void)ble_gap_terminate(ch, BLE_ERR_REM_USER_CONN_TERM);
      had_peer = true;
    }
  }
#endif
  if (h != NO_CONN && s_server != nullptr) {
    s_server->disconnect(h);
  }
  if (had_peer) {
    on_peer_disconnected();
  }
  service_pending_cobs_resets();
}

void gunkdong_ble_on_boot_button_tap() {
  const uint32_t now_ms = nonzero_ms(millis());
  s_pairing_tap_ms    = now_ms;
  s_last_bus_awake_ms = now_ms;
  if (s_parked_ble_asleep) {
    s_parked_ble_asleep = false;
    if (s_stack_started && s_cfg.ble_enabled != 0U && !s_usb_cobs_open && !is_link_connected()) {
      s_rearm_adv_at_ms = 0U;
      ensure_advertising_started();
    }
  }
}

int gunkdong_ble_cobs_available() {
  if (s_usb_cobs_open) {
    return 0;
  }
  if (s_cobs_head >= s_cobs_tail) {
    return (int)(s_cobs_head - s_cobs_tail);
  }
  return (int)(COBS_RX_RING_SIZE - s_cobs_tail + s_cobs_head);
}

int gunkdong_ble_cobs_read() {
  if (s_usb_cobs_open || s_cobs_tail == s_cobs_head) return -1;
  const uint8_t b = s_cobs_ring[s_cobs_tail];
  s_cobs_tail = (uint16_t)((s_cobs_tail + 1U) % COBS_RX_RING_SIZE);
  return (int)b;
}

void gunkdong_ble_cobs_write(const uint8_t *data, size_t len) {
  notify_cobs_chunked(data, len);
  gunkdong_led_pulse_ble();
}

uint32_t gunkdong_ble_get_cobs_notif_count() {
  return __atomic_load_n(&s_cobs_notif_cnt, __ATOMIC_RELAXED);
}

void gunkdong_ble_reset_cobs_notif_count() {
  __atomic_store_n(&s_cobs_notif_cnt, 0UL, __ATOMIC_RELAXED);
}

int gunkdong_ble_elm_available() {
  if (s_elm_reset_needed) {
    s_elm_reset_needed = false;
    gunkdong_elm_reset(false);
  }
  if (s_elm_head >= s_elm_tail) {
    return (int)(s_elm_head - s_elm_tail);
  }
  return (int)(ELM_RX_RING_SIZE - s_elm_tail + s_elm_head);
}

int gunkdong_ble_elm_read() {
  if (s_elm_tail == s_elm_head) return -1;
  const uint8_t b = s_elm_ring[s_elm_tail];
  s_elm_tail = (uint16_t)((s_elm_tail + 1U) % ELM_RX_RING_SIZE);
  return (int)b;
}

void gunkdong_ble_elm_write(const uint8_t *data, size_t len) {
  if (data == nullptr || len == 0U || s_active_conn_handle == NO_CONN ||
      s_active_role != ROLE_ELM || s_usb_cobs_open) {
    return;
  }
  portENTER_CRITICAL(&s_elm_tx_mux);
  for (size_t i = 0; i < len; ++i) {
    const uint16_t next = (uint16_t)((s_elm_tx_head + 1U) % ELM_TX_RING_SIZE);
    if (next == s_elm_tx_tail) break;
    s_elm_tx_ring[s_elm_tx_head] = data[i];
    s_elm_tx_head = next;
  }
  portEXIT_CRITICAL(&s_elm_tx_mux);
}

void gunkdong_ble_service(bool bus_awake, bool usb_host_active) {
  service_pending_cobs_resets();
  const uint32_t now_ms = millis();
  const uint32_t nz_now = nonzero_ms(now_ms);
  const bool link_up_pre = is_link_connected();

  if (bus_awake || usb_host_active) {
    s_last_bus_awake_ms = nz_now;
    if (s_parked_ble_asleep) {
      s_parked_ble_asleep = false;
      if (s_stack_started && s_cfg.ble_enabled != 0U && !usb_host_active && !link_up_pre) {
        s_rearm_adv_at_ms = 0U;
        ensure_advertising_started();
      }
    }
  } else if (link_up_pre) {
    // Keep 5-minute parked idle timer anchored while a BLE client is actively connected
    s_last_bus_awake_ms = nz_now;
  } else if (!s_parked_ble_asleep && s_last_bus_awake_ms != 0U &&
             (uint32_t)(now_ms - s_last_bus_awake_ms) >= BLE_PARKED_SLEEP_MS) {
    // 5 minutes of dead-silent CAN bus with no BLE connection -> auto-sleep BLE advertising
    s_parked_ble_asleep = true;
    s_rearm_adv_at_ms   = 0U;
    s_force_fresh_adv   = false;
    stop_advertising_if_needed();
  }

  if (usb_host_active != s_usb_cobs_open) {
    s_usb_cobs_open = usb_host_active;
    if (usb_host_active) {
      stop_advertising_if_needed();
      portENTER_CRITICAL(&s_state_mux);
      s_rearm_adv_at_ms = 0U;
      s_cobs_head = 0U;
      s_cobs_tail = 0U;
      s_elm_head  = 0U;
      s_elm_tail  = 0U;
      if (s_active_conn_handle != NO_CONN) {
        s_pending_disc_handle = s_active_conn_handle;
      }
      portEXIT_CRITICAL(&s_state_mux);
      gunkdong_cobs_clear_ble_rx();
      gunkdong_cobs_disable_raw_stream();
    } else {
      s_adv_launched    = false;
      s_rearm_adv_at_ms = nonzero_ms(now_ms + ADV_DISC_SETTLE_MS);
    }
  }

  if (s_elm_reset_needed && s_active_role != ROLE_ELM) {
    s_elm_reset_needed = false;
    gunkdong_elm_reset(false);
  }

  const bool is_conn = is_link_connected();
  const bool adv_now = s_cfg.ble_enabled != 0U && !usb_host_active && !is_conn && is_radio_advertising();
  gunkdong_led_set_ble_unpaired(s_cfg.ble_enabled != 0U && s_bound_host_id == 0U && !usb_host_active && !is_conn);
  gunkdong_led_set_ble_paired_waiting(s_cfg.ble_enabled != 0U && s_bound_host_id != 0U && !usb_host_active && !is_conn);
  gunkdong_led_set_ble_advertising(adv_now);
  gunkdong_led_set_ble_state(is_conn, usb_host_active);

  if (!s_stack_started) return;

  // 1. Flush any deferred disconnect
  uint16_t disc_h = NO_CONN;
  portENTER_CRITICAL(&s_state_mux);
  disc_h = s_pending_disc_handle;
  s_pending_disc_handle = NO_CONN;
  portEXIT_CRITICAL(&s_state_mux);
  if (disc_h != NO_CONN && s_server != nullptr) {
    s_server->disconnect(disc_h);
  }

  // 2. Reconcile state ONLY after 600 ms grace (avoids BLEServer.cpp pre-increment race)
  if (s_peer_connected && s_server != nullptr && s_server->getConnectedCount() == 0U &&
      s_conn_started_ms != 0U && (uint32_t)(now_ms - s_conn_started_ms) >= 600UL) {
    on_peer_disconnected();
    service_pending_cobs_resets();
  }

  // 3. Delayed master BLE-off
  if (s_off_at_ms != 0U) {
    if (!time_reached(now_ms, s_off_at_ms)) return;
    s_off_at_ms = 0U;
    stop_advertising_if_needed();
    if (s_server != nullptr && s_active_conn_handle != NO_CONN) {
      s_server->disconnect(s_active_conn_handle);
    }
    on_peer_disconnected();
    service_pending_cobs_resets();
  }
  if (!s_cfg.ble_enabled) {
    stop_advertising_if_needed();
    return;
  }

  // 4. Drain paced 20-byte ELM327 notifications (>= 25 ms after client write ACK)
  service_elm_tx_drain(now_ms);

  // 5. Sample RSSI @ 1 Hz while connected (skip first 1500 ms so initial GATT/MTU handshake is untouched)
#if defined(CONFIG_BT_NIMBLE_ENABLED) || defined(CONFIG_NIMBLE_ENABLED)
  if (is_conn && s_active_conn_handle != NO_CONN &&
      s_conn_started_ms != 0U && (uint32_t)(now_ms - s_conn_started_ms) >= 1500UL &&
      (uint32_t)(now_ms - s_last_rssi_ms) >= 1000UL) {
    s_last_rssi_ms = now_ms;
    int8_t rssi = 0;
    if (ble_gap_conn_rssi(s_active_conn_handle, &rssi) == 0) {
      s_last_rssi = rssi;
    }
  }
#endif

  // 6. Strict 1-client-at-a-time advertising (also guard NimBLE's ~100 ms CONNECT_IND -> LL_VERSION_IND
  // pre-GAP_CONNECT window so we NEVER fire HCI adv commands during Connection Events #0..#2!)
  if (s_parked_ble_asleep) {
    s_ll_preconn_seen = false;
    stop_advertising_if_needed();
    gunkdong_led_set_ble_advertising(false);
    return;
  }
  if (usb_host_active || is_link_connected()) {
    s_ll_preconn_seen = false;
    stop_advertising_if_needed();
    gunkdong_led_set_ble_advertising(false);
    return;
  }
  if (has_any_nimble_ll_conn()) {
    if (!s_ll_preconn_seen) {
      s_ll_preconn_seen = true;
      ble_dbg_printf("LL CONNECT_IND rx (establishing LL_VERSION_IND...)");
    }
    return;
  }
  if (s_ll_preconn_seen) {
    s_ll_preconn_seen = false;
    s_adv_launched    = false;
    s_force_fresh_adv = true;
    s_rearm_adv_at_ms = nonzero_ms(now_ms + 50UL);
    ble_dbg_printf("LL EARLY_DROP before GAP_CONNECT (0x23e) -> fresh adv in 50ms");
    return;
  }
  const uint32_t rearm_at = s_rearm_adv_at_ms;
  if (rearm_at != 0U) {
    if (!time_reached(now_ms, rearm_at)) return;
    s_rearm_adv_at_ms = 0U;
  }
  if (s_force_fresh_adv) {
    s_force_fresh_adv = false;
    // ESP-NimBLE CONFIG_BT_NIMBLE_ENABLE_CONN_REATTEMPT=1 silently calls ble_gap_slave_adv_reattempt()
    // on 0x208/0x23e with reattempt=1, which skips HCI_LE_Set_Advertising_Parameters (0x2006) in libbt.a!
    // Always stop any auto-reattempted adv after our 150 ms settle and start a clean full advertisement.
    if (is_radio_advertising()) {
      BLEDevice::stopAdvertising();
    }
    s_adv_launched = false;
  }
  if (!is_radio_advertising()) {
    ensure_advertising_started();
  }
  const bool radio_adv = !usb_host_active && !is_link_connected() && is_radio_advertising();
  gunkdong_led_set_ble_advertising(radio_adv);

#if GD_BLE_SERIAL_DIAG
  if ((uint32_t)(now_ms - s_last_idle_dbg_ms) >= 3000UL) {
    s_last_idle_dbg_ms = now_ms;
    // Avoid SAR_ADC / REGI2C analog RF contention while advertising unless CAN bus is awake (>= 15 s)
    if (bus_awake && (uint32_t)(now_ms - s_last_idle_vbat_ms) >= 15000UL) {
      s_last_idle_vbat_ms   = now_ms;
      s_cached_idle_vbat_mv = gunkdong_peek_vbat_mv();
    }
    ble_dbg_printf("adv=%d ownAddrType=%u addr=%s twaiErrIsr=%lu loopMaxUs=%lu vbat=%umV",
                   radio_adv ? 1 : 0,
                   (unsigned)s_own_addr_type,
                   s_own_addr_str,
                   (unsigned long)gunkdong_twai_get_err_isr_count(),
                   (unsigned long)gunkdong_take_loop_max_us(),
                   (unsigned)s_cached_idle_vbat_mv);
  }
#else
  (void)s_last_idle_dbg_ms;
  (void)s_last_idle_vbat_ms;
  (void)s_cached_idle_vbat_mv;
#endif
}
