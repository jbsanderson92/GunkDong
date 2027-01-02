/*
 * GunkDong(TM) v2.0 - Passive Universal Vehicle Classifier, Telemetry Snooper & C6 Die Temp
 * Copyright (c) 2026 John Benjamin Sanderson / Sanderson Tech LLC.
 * SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
 *
 * Strictly passive (0x00 CAN TX): classifies Saab 9440 (03-06 vs 07-14), 9600,
 * 9400, 95NG, 9000, Saab Cousins, and non-Saab makes (Ford, GM/Opel W0L/1G,
 * Toyota, VW/Audi, Honda, BMW, Mercedes, Chrysler, Hyundai/Kia, Subaru, Nissan).
 */
#pragma once

#include <Arduino.h>
#include <stdint.h>
#include "gunkdong_cobs_proto.h"
#include "gunkdong_twai.h"

void              gunkdong_vehicle_init();
void              gunkdong_vehicle_on_can_rx(const GunkCanMsg &msg);
void              gunkdong_vehicle_on_kline_rx(uint8_t obd_pin, const uint8_t *data, size_t len);
void              gunkdong_vehicle_service();

GdVehicleProfile  gunkdong_vehicle_get_profile();
const char       *gunkdong_vehicle_get_label();
bool              gunkdong_vehicle_is_bus_awake();
bool              gunkdong_vehicle_is_verified_saab_9440();
int16_t           gunkdong_read_mcu_temp_c10();

void              gunkdong_vehicle_fill_telemetry(GunkDongTelemetryRsp &out_rsp);
void              gunkdong_vehicle_reset_bus_activity();
