/*
 * GunkDong(TM) v2.0 - Autonomous ACC START/SET (openACC 12758248CA),
 * Comfort & Extra Blinkers, 3rd Brake 3-Pulse & Passive Diagnostic Auto-Pause
 * Copyright (c) 2026 John Benjamin Sanderson / Sanderson Tech LLC.
 * SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
 */
#pragma once

#include <Arduino.h>
#include <stdint.h>
#include "gunkdong_cobs_proto.h"
#include "gunkdong_twai.h"

void    gunkdong_autonomous_init();
void    gunkdong_autonomous_get_config(GdAutonomousConfig &out_cfg);
GunkStatus gunkdong_autonomous_set_config(const GdAutonomousConfig &cfg, bool save_nvs = true);
void    gunkdong_autonomous_factory_reset();

void    gunkdong_autonomous_set_active_mode(GdActiveMode mode);
void    gunkdong_autonomous_set_handheld_lock(bool diag_lock, bool flash_safe);
void    gunkdong_autonomous_notify_hvwu();

void    gunkdong_autonomous_on_can_rx(const GunkCanMsg &msg);
void    gunkdong_autonomous_service();

// Returns 0 when clear, or 1..5 indicating which kill-switch layer is locking TX
uint8_t gunkdong_autonomous_get_kill_layer();
uint8_t gunkdong_autonomous_get_cooldown_sec();
uint8_t gunkdong_autonomous_get_native_gunk_fw_mask();

// v3.0 Facelift (2007-2011 9440 & 2006-2010 9460) SW-CAN Cluster Info HUD & Diag Traffic Lock
bool       gunkdong_autonomous_is_diag_locked();
bool       gunkdong_autonomous_is_flash_safe();
void       gunkdong_cluster_hud_get_cfg(GdClusterHudCfg &out_cfg);
GunkStatus gunkdong_cluster_hud_set_cfg(const GdClusterHudCfg &cfg, bool save_nvs = true);
