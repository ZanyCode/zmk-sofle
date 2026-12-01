/*
 * Copyright (c) 2020 The ZMK Contributors
 *
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <zephyr/devicetree.h>
#include <zephyr/sys/util.h>

#define ZMK_COMBOS_UTIL_ONE(n) +1

#define ZMK_COMBOS_DT_LEN                                                                          \
    COND_CODE_1(DT_HAS_COMPAT_STATUS_OKAY(zmk_combos),                                             \
                (0 DT_FOREACH_CHILD_STATUS_OKAY(DT_INST(0, zmk_combos), ZMK_COMBOS_UTIL_ONE)),     \
                (0))

// Room for combos (virtual key positions are reserved for each): the devicetree's, or more with
// runtime combos (local addition for the management app).
#define ZMK_COMBOS_LEN MAX(ZMK_COMBOS_DT_LEN, CONFIG_ZMK_COMBO_MAX_COMBOS)

#define ZMK_CONDITIONAL_LAYERS_DT_LEN                                                              \
    COND_CODE_1(DT_HAS_COMPAT_STATUS_OKAY(zmk_conditional_layers),                                 \
                (0 DT_FOREACH_CHILD_STATUS_OKAY(DT_INST(0, zmk_conditional_layers),                \
                                                ZMK_COMBOS_UTIL_ONE)),                             \
                (0))

#define ZMK_CONDITIONAL_LAYERS_LEN                                                                 \
    MAX(ZMK_CONDITIONAL_LAYERS_DT_LEN, CONFIG_ZMK_CONDITIONAL_LAYERS_MAX)

#if IS_ENABLED(CONFIG_ZMK_COMBO_RUNTIME)

// --- Runtime combos and conditional layers (local addition for the management app) ---
//
// Combos live in numbered slots (0 .. ZMK_COMBOS_LEN - 1): the devicetree's combos take the first
// ones, the app adds more in free slots. Changes work at once (the lookup is rebuilt when no key
// is held), are saved with the keymap ("combo/<slot>", "condl") and reset to the devicetree.
// Layers are layer ids, as in the keymap's bindings.

#include <zmk/behavior_config.h>

#define ZMK_COMBO_NAME_LEN 24
#define ZMK_COMBO_MAX_KEYS CONFIG_ZMK_COMBO_RUNTIME_MAX_KEYS

struct zmk_combo_config {
    char name[ZMK_COMBO_NAME_LEN]; // the devicetree node name for the devicetree's combos
    uint8_t positions_count;
    uint8_t positions[ZMK_COMBO_MAX_KEYS];
    int32_t timeout_ms;
    int32_t require_prior_idle_ms; // -1: off
    uint32_t layer_mask;           // 0: all layers
    bool slow_release;
    struct zmk_bcfg_binding binding;
};

struct zmk_conditional_layer_config {
    uint32_t if_layers_mask;
    uint8_t then_layer;
};

// Is a combo in this slot? Fills `cfg` if so.
bool zmk_combo_get(uint8_t slot, struct zmk_combo_config *cfg);

// Errors: -EINVAL (values, too many keys, a position or layer that does not exist), -ENOENT (the
// behavior does not exist), -ENOSPC (no such slot).
int zmk_combo_set(uint8_t slot, const struct zmk_combo_config *cfg);
int zmk_combo_remove(uint8_t slot);

// Is the behavior bound by a combo? (A behavior slot is freed only when nothing binds it.)
bool zmk_combos_use_behavior(zmk_behavior_local_id_t id);

int zmk_conditional_layers_get(struct zmk_conditional_layer_config *cfgs, size_t max);
// Replaces the list. -EINVAL: a layer that does not exist, or more than ZMK_CONDITIONAL_LAYERS_LEN.
int zmk_conditional_layers_set(const struct zmk_conditional_layer_config *cfgs, size_t count);

// Save, discard and reset cover the conditional layers too.
bool zmk_combos_unsaved(void);
int zmk_combos_save(void);
int zmk_combos_discard(void);
int zmk_combos_reset_settings(void);

// conditional_layer.c, called by the functions above.
bool zmk_conditional_layers_unsaved(void);
int zmk_conditional_layers_save(void);
int zmk_conditional_layers_discard(void);
int zmk_conditional_layers_reset_settings(void);

#endif
