/*
 * GunkDong(TM) v2.0 - Black-Box Power-Loss & Autonomous $3E Session-Hold Engine
 * Copyright (c) 2026 John Benjamin Sanderson / Sanderson Tech LLC.
 * SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
 *
 * Stays alive on the car's +12V OBD-II rail if the batteryless Waveshare ESP32-P4
 * handheld loses 5V USB VBUS mid-flash or mid-wizard:
 *   1. Tracks exact ECU-acknowledged block/offset/segment/step progress ONLY as
 *      positive ECU responses (0x76, 0x74, 0x7B, 0x71) arrive on CAN.
 *   2. Catches USB VBUS/CDC drop or >= 1,200 ms host silence immediately, halts
 *      partial multi-frame TX cleanly, commits exact progress once to C6 NVS
 *      ("gd_job"), activates the Cobalt/Amber "SESSION HELD" LED beacon, and
 *      autonomously transmits $3E 00 every 2,000 ms to hold the ECU's 5.0s S3
 *      programming session alive until the handheld cold-boots and resumes.
 */
#pragma once

#include <Arduino.h>
#include <stdint.h>
#include "gunkdong_cobs_proto.h"
#include "gunkdong_twai.h"

void gunkdong_powerloss_init();
void gunkdong_powerloss_arm(const GdJobCheckpoint &cp);
void gunkdong_powerloss_tag_progress(const GdJobProgressTag &tag);
void gunkdong_powerloss_resume();
void gunkdong_powerloss_disarm();

void gunkdong_powerloss_notify_host_packet();
void gunkdong_powerloss_on_host_disconnect();

void gunkdong_powerloss_on_can_rx(const GunkCanMsg &msg);
void gunkdong_powerloss_on_isotp_rx(uint8_t bus, uint32_t rx_id, const uint8_t *pdu, uint16_t len);
void gunkdong_powerloss_service();

bool gunkdong_powerloss_is_armed();
bool gunkdong_powerloss_is_recovery_pending();
bool gunkdong_powerloss_is_session_held_alive();
void gunkdong_powerloss_get_state(GdJobRecoveryState &out_state);
