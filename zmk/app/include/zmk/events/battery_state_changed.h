/*
 * Copyright (c) 2020 The ZMK Contributors
 *
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <zephyr/kernel.h>
#include <zmk/event_manager.h>

struct zmk_battery_state_changed {
    // TODO: Other battery channels
    uint8_t state_of_charge;
    // Local addition: battery voltage, 0 while unknown.
    uint16_t millivolts;
};

ZMK_EVENT_DECLARE(zmk_battery_state_changed);

struct zmk_peripheral_battery_state_changed {
    uint8_t source;
    // TODO: Other battery channels
    uint8_t state_of_charge;
    // Local addition: battery voltage, 0 while unknown (older peripheral, or disconnected).
    uint16_t millivolts;
};

ZMK_EVENT_DECLARE(zmk_peripheral_battery_state_changed);