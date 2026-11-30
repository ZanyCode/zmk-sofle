/*
 * Copyright (c) 2026 The ZMK Contributors
 *
 * SPDX-License-Identifier: MIT
 */

#include <app_version.h>

#include <zmk/firmware_version.h>

#ifndef ZMK_FIRMWARE_COMMIT
#define ZMK_FIRMWARE_COMMIT ""
#endif

const char *zmk_firmware_version(void) { return APP_VERSION_STRING; }

const char *zmk_firmware_commit(void) { return ZMK_FIRMWARE_COMMIT; }
