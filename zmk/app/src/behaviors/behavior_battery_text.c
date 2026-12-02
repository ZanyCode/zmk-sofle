/*
 * Copyright (c) 2025 The ZMK Contributors
 *
 * SPDX-License-Identifier: MIT
 */

#define DT_DRV_COMPAT zmk_behavior_battery_text

#include <zephyr/device.h>
#include <drivers/behavior.h>
#include <zephyr/logging/log.h>

#include <zmk/behavior.h>
#include <zmk/behavior_queue.h>
#include <zmk/battery.h>

#if IS_ENABLED(CONFIG_ZMK_SPLIT_BLE_CENTRAL_BATTERY_LEVEL_FETCHING)
#include <zmk/split/central.h>
#endif

#include <dt-bindings/zmk/keys.h>

LOG_MODULE_DECLARE(zmk, CONFIG_ZMK_LOG_LEVEL);

// Helper function to get the key code for a digit (0-9)
static uint32_t digit_to_keycode(uint8_t digit) {
    switch (digit) {
    case 0:
        return N0;
    case 1:
        return N1;
    case 2:
        return N2;
    case 3:
        return N3;
    case 4:
        return N4;
    case 5:
        return N5;
    case 6:
        return N6;
    case 7:
        return N7;
    case 8:
        return N8;
    case 9:
        return N9;
    default:
        return N0;
    }
}

// Helper function to queue a single character
static int queue_char(const struct zmk_behavior_binding_event *event, uint32_t keycode,
                      uint32_t tap_ms, uint32_t wait_ms) {
    struct zmk_behavior_binding binding = {
        .behavior_dev = "kp",
        .param1 = keycode,
    };

    zmk_behavior_queue_add(event, binding, true, tap_ms);
    zmk_behavior_queue_add(event, binding, false, wait_ms);

    return 0;
}

// Queue a battery voltage as volts with two decimals ("3.92"), or "?" while unknown.
static void queue_volts(const struct zmk_behavior_binding_event *event, uint16_t millivolts,
                        uint32_t tap_ms, uint32_t wait_ms) {
    if (millivolts == 0) {
        queue_char(event, QUESTION, tap_ms, wait_ms);
        return;
    }

    uint16_t centivolts = (millivolts + 5) / 10;
    queue_char(event, digit_to_keycode((centivolts / 100) % 10), tap_ms, wait_ms);
    queue_char(event, DOT, tap_ms, wait_ms);
    queue_char(event, digit_to_keycode((centivolts / 10) % 10), tap_ms, wait_ms);
    queue_char(event, digit_to_keycode(centivolts % 10), tap_ms, wait_ms);
}

static int on_keymap_binding_pressed(struct zmk_behavior_binding *binding,
                                     struct zmk_behavior_binding_event event) {
    const uint32_t tap_ms = 20;
    const uint32_t wait_ms = 30;

    // Local addition: the voltage instead of the percentage (which is a straight line from
    // 3.45 V to 4.20 V and does not follow a LiPo's discharge curve).
    uint16_t local_mv = zmk_battery_millivolts();

    uint16_t peripheral_mv = 0;
#if IS_ENABLED(CONFIG_ZMK_SPLIT_BLE_CENTRAL_BATTERY_LEVEL_FETCHING)
    if (zmk_split_central_get_peripheral_battery_millivolts(0, &peripheral_mv) < 0) {
        peripheral_mv = 0;
    }
#endif

    // Output format: "L:3.92V R:3.87V"
    queue_char(&event, L, tap_ms, wait_ms);
    queue_char(&event, COLON, tap_ms, wait_ms);
    queue_volts(&event, local_mv, tap_ms, wait_ms);
    queue_char(&event, LS(V), tap_ms, wait_ms);
    queue_char(&event, SPACE, tap_ms, wait_ms);
    queue_char(&event, R, tap_ms, wait_ms);
    queue_char(&event, COLON, tap_ms, wait_ms);
    queue_volts(&event, peripheral_mv, tap_ms, wait_ms);
    queue_char(&event, LS(V), tap_ms, wait_ms);

    LOG_DBG("Battery text output queued: L:%u mV R:%u mV", local_mv, peripheral_mv);

    return ZMK_BEHAVIOR_OPAQUE;
}

static int on_keymap_binding_released(struct zmk_behavior_binding *binding,
                                      struct zmk_behavior_binding_event event) {
    // Nothing to do on release
    return ZMK_BEHAVIOR_OPAQUE;
}

static const struct behavior_driver_api behavior_battery_text_driver_api = {
    .binding_pressed = on_keymap_binding_pressed,
    .binding_released = on_keymap_binding_released,
};

static int behavior_battery_text_init(const struct device *dev) { return 0; }

#define BAT_TEXT_INST(n)                                                                           \
    BEHAVIOR_DT_INST_DEFINE(n, behavior_battery_text_init, NULL, NULL, NULL, POST_KERNEL,          \
                            CONFIG_KERNEL_INIT_PRIORITY_DEFAULT,                                   \
                            &behavior_battery_text_driver_api);

DT_INST_FOREACH_STATUS_OKAY(BAT_TEXT_INST)
