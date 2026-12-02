/*
 * Copyright (c) 2026 The ZMK Contributors
 *
 * SPDX-License-Identifier: MIT
 */

// Device information and status for the management app: firmware versions of both halves,
// battery levels, output and connection state; putting a half into update mode.

#include <string.h>

#include <zephyr/devicetree.h>
#include <zephyr/drivers/hwinfo.h>
#include <zephyr/kernel.h>
#include <zephyr/logging/log.h>
LOG_MODULE_DECLARE(zmk_studio, CONFIG_ZMK_STUDIO_LOG_LEVEL);

#include <zmk/behavior.h>
#include <zmk/endpoints.h>
#include <zmk/events/position_state_changed.h>
#include <zmk/firmware_version.h>
#include <zmk/studio/rpc.h>

#if IS_ENABLED(CONFIG_ZMK_BATTERY_REPORTING)
#include <zmk/battery.h>
#endif
#if IS_ENABLED(CONFIG_ZMK_BLE)
#include <zmk/ble.h>
#endif
#if IS_ENABLED(CONFIG_ZMK_USB)
#include <zmk/usb.h>
#endif
#if IS_ENABLED(CONFIG_ZMK_SPLIT)
#include <zmk/split/central.h>
#endif

// Bumped when a message of the protocol changes incompatibly.
#define ZMK_DEVICE_PROTOCOL_VERSION 1

ZMK_RPC_SUBSYSTEM(device)

#define DEVICE_RESPONSE(type, ...) ZMK_RPC_RESPONSE(device, type, __VA_ARGS__)

#define COPY_STRING(dest, src) strncpy(dest, src, sizeof(dest) - 1)

zmk_studio_Response get_info(const zmk_studio_Request *req) {
    zmk_device_Info info = zmk_device_Info_init_zero;

    info.protocol_version = ZMK_DEVICE_PROTOCOL_VERSION;
    COPY_STRING(info.name, CONFIG_ZMK_KEYBOARD_NAME);

#if IS_ENABLED(CONFIG_HWINFO)
    ssize_t id_size = hwinfo_get_device_id(info.serial_number.bytes, sizeof(info.serial_number.bytes));
    info.serial_number.size = MAX(id_size, 0);
#endif

    info.has_left = true;
    COPY_STRING(info.left.zmk_version, zmk_firmware_version());
    COPY_STRING(info.left.commit, zmk_firmware_commit());

#if IS_ENABLED(CONFIG_ZMK_SPLIT_BLE) && IS_ENABLED(CONFIG_ZMK_SPLIT_ROLE_CENTRAL)
    if (zmk_split_central_get_peripheral_firmware_commit(0, info.right.commit,
                                                         sizeof(info.right.commit)) > 0) {
        info.has_right = true;
    }
#endif

    return DEVICE_RESPONSE(get_info, info);
}

zmk_studio_Response get_status(const zmk_studio_Request *req) {
    zmk_device_Status status = zmk_device_Status_init_zero;

    status.has_left = true;
    status.left.connected = true;
#if IS_ENABLED(CONFIG_ZMK_BATTERY_REPORTING)
    status.left.battery_percent = zmk_battery_state_of_charge();
    status.left.battery_millivolts = zmk_battery_millivolts();
#endif

#if IS_ENABLED(CONFIG_ZMK_SPLIT_BLE) && IS_ENABLED(CONFIG_ZMK_SPLIT_ROLE_CENTRAL)
    status.has_right = true;
    status.right.connected = zmk_split_central_is_peripheral_connected(0);
#if IS_ENABLED(CONFIG_ZMK_SPLIT_BLE_CENTRAL_BATTERY_LEVEL_FETCHING)
    uint8_t level = 0;
    if (zmk_split_central_get_peripheral_battery_level(0, &level) == 0) {
        status.right.battery_percent = level;
    }
    uint16_t millivolts = 0;
    if (zmk_split_central_get_peripheral_battery_millivolts(0, &millivolts) == 0) {
        status.right.battery_millivolts = millivolts;
    }
#endif
#endif

    switch (zmk_endpoint_get_selected().transport) {
    case ZMK_TRANSPORT_USB:
        status.output = zmk_device_Output_OUTPUT_USB;
        break;
    case ZMK_TRANSPORT_BLE:
        status.output = zmk_device_Output_OUTPUT_BLE;
        break;
    default:
        status.output = zmk_device_Output_OUTPUT_NONE;
        break;
    }

#if IS_ENABLED(CONFIG_ZMK_BLE)
    status.ble_profile = zmk_ble_active_profile_index();
    status.ble_profile_connected = zmk_ble_active_profile_is_connected();
#endif
#if IS_ENABLED(CONFIG_ZMK_USB)
    status.usb_powered = zmk_usb_is_powered();
#endif

    return DEVICE_RESPONSE(get_status, status);
}

// Update modes of the Adafruit nRF52 bootloader, started by the keymap's reset behaviors, which
// exist on both halves (so the right half can be told to run one): &ble_dfu writes magic 0xA8
// (Bluetooth update), &bootloader the USB bootloader (NICENANO drive).
#define BLE_DFU_MAGIC 0xA8

#define RESET_BEHAVIOR(node)                                                                       \
    {DEVICE_DT_NAME(node), DT_PROP_OR(node, magic, 0), DT_PROP_OR(node, bootloader, false)},

static const char *update_behavior(bool usb) {
#if DT_HAS_COMPAT_STATUS_OKAY(zmk_behavior_reset)
    static const struct {
        const char *dev;
        uint32_t magic;
        bool bootloader;
    } reset_behaviors[] = {DT_FOREACH_STATUS_OKAY(zmk_behavior_reset, RESET_BEHAVIOR)};

    for (size_t i = 0; i < ARRAY_SIZE(reset_behaviors); i++) {
        if (usb ? (reset_behaviors[i].magic == 0 && reset_behaviors[i].bootloader)
                : reset_behaviors[i].magic == BLE_DFU_MAGIC) {
            return reset_behaviors[i].dev;
        }
    }
#endif
    return NULL;
}

static int invoke_reset(const char *behavior, uint8_t source) {
    struct zmk_behavior_binding binding = {.behavior_dev = behavior};
    struct zmk_behavior_binding_event event = {
        .timestamp = k_uptime_get(),
#if IS_ENABLED(CONFIG_ZMK_SPLIT)
        .source = source,
#endif
    };
    int err = zmk_behavior_invoke_binding(&binding, event, true);
    if (err < 0) {
        LOG_ERR("Could not start update mode (%d)", err);
    }
    return err;
}

// The left half reboots a moment later, so the response still reaches the host.
static const char *left_reset_behavior;

static void reset_left(struct k_work *work) {
    (void)invoke_reset(left_reset_behavior, ZMK_POSITION_STATE_CHANGE_SOURCE_LOCAL);
}

static K_WORK_DELAYABLE_DEFINE(reset_left_work, reset_left);

#define UPDATE_MODE_RESULT(result)                                                                 \
    DEVICE_RESPONSE(enter_update_mode, zmk_device_UpdateModeResult_UPDATE_MODE_##result)

zmk_studio_Response enter_update_mode(const zmk_studio_Request *req) {
    const zmk_device_UpdateModeRequest *mode = &req->subsystem.device.request_type.enter_update_mode;
    const char *behavior = update_behavior(mode->usb);

    if (!behavior) {
        return UPDATE_MODE_RESULT(NOT_SUPPORTED);
    }

    if (mode->side == zmk_device_Side_SIDE_LEFT) {
        LOG_INF("Entering %s update mode on request", mode->usb ? "USB" : "Bluetooth");
        left_reset_behavior = behavior;
        k_work_schedule(&reset_left_work, K_MSEC(500));
        return UPDATE_MODE_RESULT(OK);
    }

#if IS_ENABLED(CONFIG_ZMK_SPLIT_BLE) && IS_ENABLED(CONFIG_ZMK_SPLIT_ROLE_CENTRAL)
    if (!zmk_split_central_is_peripheral_connected(0)) {
        return UPDATE_MODE_RESULT(NOT_CONNECTED);
    }
    LOG_INF("Sending the right half into %s update mode", mode->usb ? "USB" : "Bluetooth");
    return invoke_reset(behavior, 0) < 0 ? UPDATE_MODE_RESULT(FAILED) : UPDATE_MODE_RESULT(OK);
#else
    return UPDATE_MODE_RESULT(NOT_SUPPORTED);
#endif
}

ZMK_RPC_SUBSYSTEM_HANDLER(device, get_info, ZMK_STUDIO_RPC_HANDLER_UNSECURED);
ZMK_RPC_SUBSYSTEM_HANDLER(device, get_status, ZMK_STUDIO_RPC_HANDLER_UNSECURED);
ZMK_RPC_SUBSYSTEM_HANDLER(device, enter_update_mode, ZMK_STUDIO_RPC_HANDLER_UNSECURED);
