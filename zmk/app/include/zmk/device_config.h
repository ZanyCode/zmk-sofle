/*
 * Copyright (c) 2026 The ZMK Contributors
 *
 * SPDX-License-Identifier: MIT
 */

// Device settings changeable at runtime (local addition, management app phase 5): the options
// config/*.conf sets (idle and sleep times, debounce, battery reporting, lighting limits and
// steps). Both halves run on the same values: the central sends them to the peripheral over the
// split service (ZMK_SPLIT_BT_DEVICE_CONFIG_UUID) when they change and on every connection; the
// peripheral keeps what it got, so it works the same after a restart on its own.
//
// The struct is also the saved record and the split message (after a type byte): keep it packed,
// only append fields, and bump ZMK_DEVICE_CONFIG_MSG_CONFIG when the layout changes.

#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <zephyr/sys/util.h>

#define ZMK_DCFG_UNDERGLOW_OFF_IDLE BIT(0)
#define ZMK_DCFG_UNDERGLOW_OFF_USB BIT(1)
#define ZMK_DCFG_BACKLIGHT_OFF_IDLE BIT(2)
#define ZMK_DCFG_BACKLIGHT_OFF_USB BIT(3)

struct zmk_device_config {
    uint16_t idle_s;             // 0: never idle
    uint16_t sleep_min;          // 0: never sleep
    uint16_t battery_interval_s; // battery reading interval
    uint16_t battery_bar_ms;     // battery bar after start and idle; 0: none
    uint8_t debounce_press_ms;
    uint8_t debounce_release_ms;
    uint8_t underglow_brt_min; // percent; the underglow's brightness range maps onto min..max
    uint8_t underglow_brt_max;
    uint8_t underglow_hue_step; // what one press of the lighting keys changes
    uint8_t underglow_sat_step;
    uint8_t underglow_brt_step;
    uint8_t backlight_brt_step;
    uint8_t flags; // ZMK_DCFG_*
} __packed;

// The underglow's and backlight's state (as the lighting keys change it), set by the app on both
// halves. Each module saves its own state, as for the keys.
struct zmk_underglow_settings {
    uint16_t hue; // 0..359
    uint8_t saturation;
    uint8_t brightness;
    uint8_t speed; // 1..5
    uint8_t effect;
    uint8_t on;
} __packed;

struct zmk_backlight_settings {
    uint8_t brightness;
    uint8_t on;
} __packed;

// Split message types (first byte of a write to, or read from, the peripheral's characteristic).
#define ZMK_DEVICE_CONFIG_MSG_CONFIG 1    // + struct zmk_device_config
#define ZMK_DEVICE_CONFIG_MSG_UNDERGLOW 2 // + struct zmk_underglow_settings
#define ZMK_DEVICE_CONFIG_MSG_BACKLIGHT 3 // + struct zmk_backlight_settings
#define ZMK_DEVICE_CONFIG_MSG_MAX_LEN (1 + sizeof(struct zmk_device_config))

/** The values in effect now. */
const struct zmk_device_config *zmk_device_config(void);

/** The firmware's values (Kconfig). */
void zmk_device_config_defaults(struct zmk_device_config *out);

/** 0, or -EINVAL for a value out of range, -ENOTSUP for a feature the firmware lacks. */
int zmk_device_config_validate(const struct zmk_device_config *cfg);

/** Validates and applies; the central then sends it to the peripheral. Kept by save (central). */
int zmk_device_config_set(const struct zmk_device_config *cfg);

bool zmk_device_config_unsaved(void);
int zmk_device_config_save(void);
int zmk_device_config_discard(void);
int zmk_device_config_reset_settings(void);

/** Applies on both halves (asynchronously, on the system work queue). */
int zmk_device_config_set_underglow(const struct zmk_underglow_settings *s);
int zmk_device_config_set_backlight(const struct zmk_backlight_settings *s);

/** The peripheral's values as last read by the central; -ENODATA if unknown (not connected,
 * older firmware). */
int zmk_device_config_peripheral(struct zmk_device_config *out);

// Split transport hooks.

/** Peripheral: a message the central wrote. Returns 0 or a negative error. */
int zmk_device_config_receive(const uint8_t *buf, size_t len);

/** Peripheral: what a read returns (type byte + config); returns the length. */
size_t zmk_device_config_encode(uint8_t *buf, size_t len);

/** Central: the peripheral's characteristic was read (after connecting or after a write). */
void zmk_device_config_on_peripheral_read(const uint8_t *buf, size_t len, bool first);

/** Central: the peripheral disconnected. */
void zmk_device_config_on_peripheral_lost(void);

/** Central transport (split/bluetooth/central.c): writes a message to the peripherals that have
 * the characteristic, then reads it back. Returns how many got it, or a negative error. */
int zmk_split_bt_central_write_device_config(const uint8_t *msg, size_t len);
