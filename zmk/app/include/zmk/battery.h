/*
 * Copyright (c) 2021 The ZMK Contributors
 *
 * SPDX-License-Identifier: MIT
 */

#pragma once

uint8_t zmk_battery_state_of_charge(void);

// Local addition: the last battery reading in millivolts, 0 before the first one.
uint16_t zmk_battery_millivolts(void);

// Local addition (device settings): restarts the readings with the interval in effect now.
void zmk_battery_interval_changed(void);
