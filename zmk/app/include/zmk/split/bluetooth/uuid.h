/*
 * Copyright (c) 2020 The ZMK Contributors
 *
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <zephyr/bluetooth/uuid.h>

#ifndef BT_UUID_NUM_OF_DIGITALS
#define BT_UUID_NUM_OF_DIGITALS BT_UUID_DECLARE_16(0x2909)
#endif

#define ZMK_BT_SPLIT_UUID(num) BT_UUID_128_ENCODE(num, 0x0096, 0x7107, 0xc967, 0xc5cfb1c2482a)
#define ZMK_SPLIT_BT_SERVICE_UUID ZMK_BT_SPLIT_UUID(0x00000000)
#define ZMK_SPLIT_BT_CHAR_POSITION_STATE_UUID ZMK_BT_SPLIT_UUID(0x00000001)
#define ZMK_SPLIT_BT_CHAR_RUN_BEHAVIOR_UUID ZMK_BT_SPLIT_UUID(0x00000002)
#define ZMK_SPLIT_BT_CHAR_SENSOR_STATE_UUID ZMK_BT_SPLIT_UUID(0x00000003)
#define ZMK_SPLIT_BT_UPDATE_HID_INDICATORS_UUID ZMK_BT_SPLIT_UUID(0x00000004)
#define ZMK_SPLIT_BT_SELECT_PHYS_LAYOUT_UUID ZMK_BT_SPLIT_UUID(0x00000005)
#define ZMK_SPLIT_BT_INPUT_EVENT_UUID ZMK_BT_SPLIT_UUID(0x00000006)
// Local addition, numbered apart from upstream's: the peripheral's firmware commit (read only).
#define ZMK_SPLIT_BT_FIRMWARE_COMMIT_UUID ZMK_BT_SPLIT_UUID(0x00000100)
// Local addition: device settings (zmk/device_config.h), written by the central, read back.
#define ZMK_SPLIT_BT_DEVICE_CONFIG_UUID ZMK_BT_SPLIT_UUID(0x00000101)
// Local addition: battery voltage (uint16 mV, little endian) and level (uint8 %), read and
// notified with each battery reading that changes either.
#define ZMK_SPLIT_BT_BATTERY_MV_UUID ZMK_BT_SPLIT_UUID(0x00000102)
