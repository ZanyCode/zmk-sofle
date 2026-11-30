/*
 * Copyright (c) 2026 The ZMK Contributors
 *
 * SPDX-License-Identifier: MIT
 */

// Device information and status for the management app: firmware versions of both halves,
// battery levels, output and connection state.

#include <string.h>

#include <zephyr/drivers/hwinfo.h>
#include <zephyr/logging/log.h>
LOG_MODULE_DECLARE(zmk_studio, CONFIG_ZMK_STUDIO_LOG_LEVEL);

#include <zmk/endpoints.h>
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
#endif

#if IS_ENABLED(CONFIG_ZMK_SPLIT_BLE) && IS_ENABLED(CONFIG_ZMK_SPLIT_ROLE_CENTRAL)
    status.has_right = true;
    status.right.connected = zmk_split_central_is_peripheral_connected(0);
#if IS_ENABLED(CONFIG_ZMK_SPLIT_BLE_CENTRAL_BATTERY_LEVEL_FETCHING)
    uint8_t level = 0;
    if (zmk_split_central_get_peripheral_battery_level(0, &level) == 0) {
        status.right.battery_percent = level;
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

ZMK_RPC_SUBSYSTEM_HANDLER(device, get_info, ZMK_STUDIO_RPC_HANDLER_UNSECURED);
ZMK_RPC_SUBSYSTEM_HANDLER(device, get_status, ZMK_STUDIO_RPC_HANDLER_UNSECURED);
