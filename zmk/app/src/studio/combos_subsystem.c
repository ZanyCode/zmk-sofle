/*
 * Copyright (c) 2026 The ZMK Contributors
 *
 * SPDX-License-Identifier: MIT
 */

// Combos and conditional layers for the management app (phase 4): read, add, change, remove.
// The work is in combo.c and conditional_layer.c (see zmk/combos.h).

#include <zephyr/logging/log.h>
LOG_MODULE_DECLARE(zmk_studio, CONFIG_ZMK_STUDIO_LOG_LEVEL);

#include <string.h>
#include <zmk/combos.h>
#include <zmk/studio/rpc.h>

ZMK_RPC_SUBSYSTEM(combos)

#define COMBOS_RESPONSE(type, ...) ZMK_RPC_RESPONSE(combos, type, __VA_ARGS__)

static zmk_combos_SetResult set_result(int ret) {
    switch (ret) {
    case 0:
        return zmk_combos_SetResult_SET_OK;
    case -EINVAL:
        return zmk_combos_SetResult_SET_ERR_INVALID;
    case -ENOENT:
        return zmk_combos_SetResult_SET_ERR_UNKNOWN_BEHAVIOR;
    case -ENOSPC:
        return zmk_combos_SetResult_SET_ERR_NO_SLOT;
    default:
        return zmk_combos_SetResult_SET_ERR_GENERIC;
    }
}

static void raise_unsaved(void) {
    raise_zmk_studio_rpc_notification((struct zmk_studio_rpc_notification){
        .notification = ZMK_RPC_NOTIFICATION(keymap, unsaved_changes_status_changed, true)});
}

static zmk_studio_Response get_info(const zmk_studio_Request *req) {
    static struct zmk_combo_config cfg;
    static struct zmk_conditional_layer_config rules[ZMK_CONDITIONAL_LAYERS_LEN];

    zmk_combos_InfoResponse resp = zmk_combos_InfoResponse_init_zero;
    resp.max_combos = MIN(ZMK_COMBOS_LEN, ARRAY_SIZE(resp.combo_slots));
    resp.max_keys_per_combo = ZMK_COMBO_MAX_KEYS;
    resp.max_conditional_layers = MIN(ZMK_CONDITIONAL_LAYERS_LEN, ARRAY_SIZE(resp.conditional_layers));

    for (int s = 0; s < resp.max_combos; s++) {
        if (zmk_combo_get(s, &cfg)) {
            resp.combo_slots[resp.combo_slots_count++] = s;
        }
    }

    int n = zmk_conditional_layers_get(rules, resp.max_conditional_layers);
    for (int i = 0; i < n; i++) {
        resp.conditional_layers[i] = (zmk_combos_ConditionalLayer){
            .if_layers = rules[i].if_layers_mask,
            .then_layer = rules[i].then_layer,
        };
    }
    resp.conditional_layers_count = n;

    return COMBOS_RESPONSE(get_info, resp);
}

static zmk_studio_Response get_combo(const zmk_studio_Request *req) {
    static struct zmk_combo_config cfg;
    uint32_t slot = req->subsystem.combos.request_type.get_combo;

    zmk_combos_Combo resp = zmk_combos_Combo_init_zero;
    resp.slot = slot;
    if (slot < ZMK_COMBOS_LEN && zmk_combo_get(slot, &cfg)) {
        strlcpy(resp.name, cfg.name, sizeof(resp.name));
        for (int i = 0; i < cfg.positions_count && i < ARRAY_SIZE(resp.key_positions); i++) {
            resp.key_positions[resp.key_positions_count++] = cfg.positions[i];
        }
        resp.has_binding = true;
        resp.binding = (zmk_keymap_BehaviorBinding){
            .behavior_id = cfg.binding.behavior,
            .param1 = cfg.binding.param1,
            .param2 = cfg.binding.param2,
        };
        resp.timeout_ms = cfg.timeout_ms;
        resp.require_prior_idle_ms = cfg.require_prior_idle_ms;
        resp.layers = cfg.layer_mask;
        resp.slow_release = cfg.slow_release;
    }
    return COMBOS_RESPONSE(get_combo, resp);
}

static zmk_studio_Response set_combo(const zmk_studio_Request *req) {
    static struct zmk_combo_config cfg;
    const zmk_combos_Combo *in = &req->subsystem.combos.request_type.set_combo;

    int ret = 0;
    if (in->slot >= ZMK_COMBOS_LEN) {
        ret = -ENOSPC;
    } else if (!in->has_binding || in->binding.behavior_id < 0 ||
               in->key_positions_count > ZMK_COMBO_MAX_KEYS) {
        ret = -EINVAL;
    } else {
        cfg = (struct zmk_combo_config){
            .positions_count = in->key_positions_count,
            .timeout_ms = in->timeout_ms,
            .require_prior_idle_ms = in->require_prior_idle_ms,
            .layer_mask = in->layers,
            .slow_release = in->slow_release,
            .binding = {.behavior = in->binding.behavior_id,
                        .param1 = in->binding.param1,
                        .param2 = in->binding.param2},
        };
        strlcpy(cfg.name, in->name, sizeof(cfg.name));
        for (int i = 0; i < in->key_positions_count; i++) {
            if (in->key_positions[i] > UINT8_MAX) {
                ret = -EINVAL;
            }
            cfg.positions[i] = in->key_positions[i];
        }
        if (ret == 0) {
            ret = zmk_combo_set(in->slot, &cfg);
        }
    }

    if (ret == 0) {
        raise_unsaved();
    }
    return COMBOS_RESPONSE(set_combo, set_result(ret));
}

static zmk_studio_Response remove_combo(const zmk_studio_Request *req) {
    uint32_t slot = req->subsystem.combos.request_type.remove_combo;
    int ret = slot < ZMK_COMBOS_LEN ? zmk_combo_remove(slot) : -ENOSPC;
    if (ret == 0) {
        raise_unsaved();
    }
    return COMBOS_RESPONSE(remove_combo, set_result(ret));
}

static zmk_studio_Response set_conditional_layers(const zmk_studio_Request *req) {
    static struct zmk_conditional_layer_config rules[ZMK_CONDITIONAL_LAYERS_LEN];
    const zmk_combos_SetConditionalLayersRequest *in =
        &req->subsystem.combos.request_type.set_conditional_layers;

    int ret = 0;
    if (in->conditional_layers_count > ZMK_CONDITIONAL_LAYERS_LEN) {
        ret = -ENOSPC;
    } else {
        for (int i = 0; i < in->conditional_layers_count; i++) {
            if (in->conditional_layers[i].then_layer > UINT8_MAX) {
                ret = -EINVAL;
            }
            rules[i] = (struct zmk_conditional_layer_config){
                .if_layers_mask = in->conditional_layers[i].if_layers,
                .then_layer = in->conditional_layers[i].then_layer,
            };
        }
        if (ret == 0) {
            ret = zmk_conditional_layers_set(rules, in->conditional_layers_count);
        }
    }

    if (ret == 0) {
        raise_unsaved();
    }
    return COMBOS_RESPONSE(set_conditional_layers, set_result(ret));
}

ZMK_RPC_SUBSYSTEM_HANDLER(combos, get_info, ZMK_STUDIO_RPC_HANDLER_UNSECURED);
ZMK_RPC_SUBSYSTEM_HANDLER(combos, get_combo, ZMK_STUDIO_RPC_HANDLER_SECURED);
ZMK_RPC_SUBSYSTEM_HANDLER(combos, set_combo, ZMK_STUDIO_RPC_HANDLER_SECURED);
ZMK_RPC_SUBSYSTEM_HANDLER(combos, remove_combo, ZMK_STUDIO_RPC_HANDLER_SECURED);
ZMK_RPC_SUBSYSTEM_HANDLER(combos, set_conditional_layers, ZMK_STUDIO_RPC_HANDLER_SECURED);

static int combos_settings_reset(void) { return zmk_combos_reset_settings(); }

ZMK_RPC_SUBSYSTEM_SETTINGS_RESET(combos, combos_settings_reset);
