/*
 * Copyright (c) 2026 The ZMK Contributors
 *
 * SPDX-License-Identifier: MIT
 */

#pragma once

// Version of the ZMK sources (zmk/app/VERSION), e.g. "0.3.0".
const char *zmk_firmware_version(void);

// Git commit of the keyboard repository the firmware was built from, e.g. "84f6add5c1e2" or
// "84f6add5c1e2-dirty" for a build with uncommitted changes. Empty if the build did not set it
// (scripts/build.sh passes -DZMK_FIRMWARE_COMMIT).
const char *zmk_firmware_commit(void);
