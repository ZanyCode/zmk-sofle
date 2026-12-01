/*
 * Copyright (c) 2026 The ZMK Contributors
 *
 * SPDX-License-Identifier: MIT
 */

// Local addition for the management app: behavior instances (hold-taps, mod-morphs, macros, tap
// dances, sticky keys, caps word, key repeat) whose configuration can be read and changed at
// runtime, saved in settings and reset to the devicetree defaults.
//
// Each configurable driver keeps its devicetree values in a const "defaults" config and runs on
// a copy in RAM (dev->config points to it). New instances come from free slots: spare
// devicetree instances listed in a "zmk,behavior-slots" node, unused until the app takes one.

#pragma once

#include <zephyr/device.h>
#include <zmk/behavior.h>
#include <zmk/stdlib.h>

#define ZMK_BCFG_NAME_LEN 24
#define ZMK_BCFG_MAX_POSITIONS 80
#define ZMK_BCFG_MAX_MACRO_STEPS CONFIG_ZMK_BEHAVIOR_CONFIG_MACRO_MAX_STEPS
#define ZMK_BCFG_MAX_TAP_DANCE_BINDINGS CONFIG_ZMK_BEHAVIOR_CONFIG_TAP_DANCE_MAX_BINDINGS
#define ZMK_BCFG_MAX_CONTINUATIONS 32
#define ZMK_BCFG_MAX_USAGE_PAGES 4

enum zmk_bcfg_type {
    ZMK_BCFG_NONE = 0,
    ZMK_BCFG_HOLD_TAP = 1,
    ZMK_BCFG_MOD_MORPH = 2,
    ZMK_BCFG_MACRO = 3,
    ZMK_BCFG_TAP_DANCE = 4,
    ZMK_BCFG_STICKY_KEY = 5,
    ZMK_BCFG_CAPS_WORD = 6,
    ZMK_BCFG_KEY_REPEAT = 7,
};

// A behavior with its parameters, by local id. Nested behaviors of hold-taps and sticky keys
// take their parameters from the key's binding: there param1/param2 are 0.
struct zmk_bcfg_binding {
    zmk_behavior_local_id_t behavior;
    uint32_t param1;
    uint32_t param2;
};

struct zmk_bcfg_hold_tap {
    int32_t tapping_term_ms;
    int32_t quick_tap_ms;          // -1: off
    int32_t require_prior_idle_ms; // -1: off
    uint8_t flavor; // 0 hold-preferred, 1 balanced, 2 tap-preferred, 3 tap-unless-interrupted
    bool hold_while_undecided;
    bool hold_while_undecided_linger;
    bool retro_tap;
    bool hold_trigger_on_release;
    zmk_behavior_local_id_t hold;
    zmk_behavior_local_id_t tap;
    uint8_t positions_count;
    uint8_t positions[ZMK_BCFG_MAX_POSITIONS];
};

struct zmk_bcfg_mod_morph {
    struct zmk_bcfg_binding normal;
    struct zmk_bcfg_binding morph;
    uint8_t mods;
    uint8_t keep_mods;
};

enum zmk_bcfg_macro_control {
    ZMK_BCFG_MACRO_BEHAVIOR = 0,
    ZMK_BCFG_MACRO_TAP = 1,
    ZMK_BCFG_MACRO_PRESS = 2,
    ZMK_BCFG_MACRO_RELEASE = 3,
    ZMK_BCFG_MACRO_TAP_TIME = 4,  // param1: ms
    ZMK_BCFG_MACRO_WAIT_TIME = 5, // param1: ms
    ZMK_BCFG_MACRO_PAUSE_FOR_RELEASE = 6,
    ZMK_BCFG_MACRO_PARAM_1TO1 = 7,
    ZMK_BCFG_MACRO_PARAM_1TO2 = 8,
    ZMK_BCFG_MACRO_PARAM_2TO1 = 9,
    ZMK_BCFG_MACRO_PARAM_2TO2 = 10,
    ZMK_BCFG_MACRO_CONTROL_COUNT,
};

struct zmk_bcfg_macro_step {
    uint8_t control;                 // enum zmk_bcfg_macro_control
    struct zmk_bcfg_binding binding; // the behavior, or the control's time in param1
};

struct zmk_bcfg_macro {
    uint16_t wait_ms;
    uint16_t tap_ms;
    uint8_t params; // 0, 1 or 2: fixed by the devicetree compatible, read-only
    uint8_t count;
    struct zmk_bcfg_macro_step steps[ZMK_BCFG_MAX_MACRO_STEPS];
};

struct zmk_bcfg_tap_dance {
    uint16_t tapping_term_ms;
    uint8_t count;
    struct zmk_bcfg_binding bindings[ZMK_BCFG_MAX_TAP_DANCE_BINDINGS];
};

struct zmk_bcfg_sticky_key {
    uint32_t release_after_ms;
    bool quick_release;
    bool lazy;
    bool ignore_modifiers;
    zmk_behavior_local_id_t behavior;
};

struct zmk_bcfg_caps_word {
    uint8_t mods;
    uint8_t count;
    uint32_t continuations[ZMK_BCFG_MAX_CONTINUATIONS]; // keycodes with implicit mods (&kp values)
};

struct zmk_bcfg_key_repeat {
    uint8_t count;
    uint16_t usage_pages[ZMK_BCFG_MAX_USAGE_PAGES];
};

struct zmk_bcfg {
    uint8_t type; // enum zmk_bcfg_type
    union {
        struct zmk_bcfg_hold_tap hold_tap;
        struct zmk_bcfg_mod_morph mod_morph;
        struct zmk_bcfg_macro macro;
        struct zmk_bcfg_tap_dance tap_dance;
        struct zmk_bcfg_sticky_key sticky_key;
        struct zmk_bcfg_caps_word caps_word;
        struct zmk_bcfg_key_repeat key_repeat;
    };
};

// First member of every configurable driver's per-instance data.
struct zmk_bcfg_common {
    char name[ZMK_BCFG_NAME_LEN]; // empty: the devicetree display name
    bool in_use;                  // false only for a free slot nobody took yet
    bool dirty;                   // changed since the last save
};

// The driver side, called on the system work queue (where behaviors run).
struct zmk_bcfg_driver_api {
    // The current configuration, or the devicetree defaults.
    int (*get)(const struct device *dev, struct zmk_bcfg *cfg, bool defaults);
    // Validated by the caller: the type matches and every behavior id resolves.
    int (*set)(const struct device *dev, const struct zmk_bcfg *cfg);
};

#if IS_ENABLED(CONFIG_ZMK_BEHAVIOR_CONFIG)

const struct zmk_bcfg_driver_api *zmk_behavior_config_api(const struct device *dev);
struct zmk_bcfg_common *zmk_behavior_config_common(const struct device *dev);
bool zmk_behavior_config_is_slot(const struct device *dev);
// Differs from the devicetree: changed config, a name, or a slot in use.
bool zmk_behavior_config_is_customized(const struct device *dev);

int zmk_behavior_config_get(const struct device *dev, struct zmk_bcfg *cfg, bool defaults);

// Errors: -ENOTSUP (not configurable), -EINVAL (wrong type or values), -ENOENT (a behavior id
// that does not exist), -ELOOP (the instance would reach itself), -EBUSY (still bound when
// freeing a slot).
int zmk_behavior_config_set(const struct device *dev, const struct zmk_bcfg *cfg, const char *name,
                            bool in_use);

bool zmk_behavior_config_unsaved(void);
int zmk_behavior_config_save(void);
int zmk_behavior_config_discard(void);
int zmk_behavior_config_reset_settings(void);

#endif

// Runs fn(arg) on the system work queue (where behaviors, combos and layers run) and waits for it.
int zmk_bcfg_on_work_queue(int (*fn)(void *arg), void *arg);

// Helpers for the drivers: a binding to and from its local-id form.

int zmk_bcfg_binding_from(struct zmk_bcfg_binding *out, const struct zmk_behavior_binding *in);
int zmk_bcfg_binding_to(struct zmk_behavior_binding *out, const struct zmk_bcfg_binding *in);
