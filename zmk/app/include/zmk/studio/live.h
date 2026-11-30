/*
 * Copyright (c) 2026 The ZMK Contributors
 *
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <stdbool.h>
#include <stdint.h>

#include <zephyr/sys/util.h>

/**
 * @brief Reports a physical key going down or up to the management app (live subsystem), if it
 *        subscribed. Called where key positions are first known (local scan and split central),
 *        before hold-taps or combos can capture them.
 */
#if IS_ENABLED(CONFIG_ZMK_STUDIO_RPC)
void zmk_studio_live_position(uint32_t position, bool pressed);
#else
static inline void zmk_studio_live_position(uint32_t position, bool pressed) {}
#endif
