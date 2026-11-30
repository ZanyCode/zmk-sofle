/*
 * Copyright (c) 2024 The ZMK Contributors
 *
 * SPDX-License-Identifier: MIT
 */

#include <zephyr/logging/log.h>
LOG_MODULE_DECLARE(zmk, CONFIG_ZMK_LOG_LEVEL);

#include <pb_encode.h>
#include <zmk/studio/rpc.h>
#include <drivers/behavior.h>
#include <zmk/hid.h>
#include <zmk/behavior_config.h>

ZMK_RPC_SUBSYSTEM(behaviors)

#define BEHAVIOR_RESPONSE(type, ...) ZMK_RPC_RESPONSE(behaviors, type, __VA_ARGS__)

static bool encode_behavior_summaries(pb_ostream_t *stream, const pb_field_t *field,
                                      void *const *arg) {
    STRUCT_SECTION_FOREACH(zmk_behavior_local_id_map, beh) {
        if (!pb_encode_tag_for_field(stream, field)) {
            return false;
        }

        if (!pb_encode_varint(stream, beh->local_id)) {
            LOG_ERR("Failed to encode behavior ID");
            return false;
        }
    }

    return true;
}

zmk_studio_Response list_all_behaviors(const zmk_studio_Request *req) {
    LOG_DBG("");
    zmk_behaviors_ListAllBehaviorsResponse beh_resp =
        zmk_behaviors_ListAllBehaviorsResponse_init_zero;
    beh_resp.behaviors.funcs.encode = encode_behavior_summaries;

    return BEHAVIOR_RESPONSE(list_all_behaviors, beh_resp);
}

struct encode_metadata_sets_state {
    const struct behavior_parameter_metadata_set *sets;
    size_t sets_len;
    size_t i;
};

static bool encode_value_description_name(pb_ostream_t *stream, const pb_field_t *field,
                                          void *const *arg) {
    struct behavior_parameter_value_metadata *state =
        (struct behavior_parameter_value_metadata *)*arg;

    if (!state->display_name) {
        return true;
    }

    if (!pb_encode_tag_for_field(stream, field)) {
        return false;
    }

    return pb_encode_string(stream, state->display_name, strlen(state->display_name));
}

static bool encode_value_description(pb_ostream_t *stream, const pb_field_t *field,
                                     void *const *arg) {
    struct encode_metadata_sets_state *state = (struct encode_metadata_sets_state *)*arg;

    const struct behavior_parameter_metadata_set *set = &state->sets[state->i];

    bool is_param1 = field->tag == zmk_behaviors_BehaviorBindingParametersSet_param1_tag;
    size_t values_len = is_param1 ? set->param1_values_len : set->param2_values_len;
    const struct behavior_parameter_value_metadata *values =
        is_param1 ? set->param1_values : set->param2_values;

    for (int val_i = 0; val_i < values_len; val_i++) {
        const struct behavior_parameter_value_metadata *val = &values[val_i];

        if (!pb_encode_tag_for_field(stream, field)) {
            return false;
        }

        zmk_behaviors_BehaviorParameterValueDescription desc =
            zmk_behaviors_BehaviorParameterValueDescription_init_zero;
        desc.name.funcs.encode = encode_value_description_name;
        desc.name.arg = (void *)val;

        switch (val->type) {
        case BEHAVIOR_PARAMETER_VALUE_TYPE_VALUE:
            desc.which_value_type = zmk_behaviors_BehaviorParameterValueDescription_constant_tag;
            desc.value_type.constant = val->value;
            break;
        case BEHAVIOR_PARAMETER_VALUE_TYPE_RANGE:
            desc.which_value_type = zmk_behaviors_BehaviorParameterValueDescription_range_tag;
            desc.value_type.range.min = val->range.min;
            desc.value_type.range.max = val->range.max;
            break;
        case BEHAVIOR_PARAMETER_VALUE_TYPE_NIL:
            desc.which_value_type = zmk_behaviors_BehaviorParameterValueDescription_nil_tag;
            break;
        case BEHAVIOR_PARAMETER_VALUE_TYPE_HID_USAGE:
            desc.which_value_type = zmk_behaviors_BehaviorParameterValueDescription_hid_usage_tag;
            desc.value_type.hid_usage.consumer_max = ZMK_HID_CONSUMER_MAX_USAGE;
            desc.value_type.hid_usage.keyboard_max = ZMK_HID_KEYBOARD_MAX_USAGE;
            break;
        case BEHAVIOR_PARAMETER_VALUE_TYPE_LAYER_ID:
            desc.which_value_type = zmk_behaviors_BehaviorParameterValueDescription_layer_id_tag;
            break;
        default:
            LOG_ERR("Unknown value description type %d", val->type);
            return false;
        }

        if (!pb_encode_submessage(stream, &zmk_behaviors_BehaviorParameterValueDescription_msg,
                                  &desc)) {
            LOG_WRN("Failed to encode submessage for set %d, value %d!", state->i, val_i);
            return false;
        }
    }

    return true;
}

static bool encode_metadata_sets(pb_ostream_t *stream, const pb_field_t *field, void *const *arg) {
    struct encode_metadata_sets_state *state = (struct encode_metadata_sets_state *)*arg;
    bool ret = true;

    LOG_DBG("Encoding the %d metadata sets with %p", state->sets_len, state->sets);

    for (int i = 0; i < state->sets_len; i++) {
        LOG_DBG("Encoding set %d", i);
        if (!pb_encode_tag_for_field(stream, field)) {
            return false;
        }

        state->i = i;
        zmk_behaviors_BehaviorBindingParametersSet msg =
            zmk_behaviors_BehaviorBindingParametersSet_init_zero;
        msg.param1.funcs.encode = encode_value_description;
        msg.param1.arg = state;
        msg.param2.funcs.encode = encode_value_description;
        msg.param2.arg = state;
        ret = pb_encode_submessage(stream, &zmk_behaviors_BehaviorBindingParametersSet_msg, &msg);
        if (!ret) {
            LOG_WRN("Failed to encode submessage for set %d", i);
            break;
        }
    }

    return ret;
}

static bool encode_behavior_name(pb_ostream_t *stream, const pb_field_t *field, void *const *arg) {
    struct zmk_behavior_ref *zbm = (struct zmk_behavior_ref *)*arg;

    if (!pb_encode_tag_for_field(stream, field)) {
        return false;
    }

    return pb_encode_string(stream, zbm->metadata.display_name, strlen(zbm->metadata.display_name));
}

static bool encode_string_arg(pb_ostream_t *stream, const pb_field_t *field, void *const *arg) {
    const char *str = (const char *)*arg;

    if (!str || !*str) {
        return true;
    }

    if (!pb_encode_tag_for_field(stream, field)) {
        return false;
    }

    return pb_encode_string(stream, str, strlen(str));
}

static struct encode_metadata_sets_state state = {};

zmk_studio_Response get_behavior_details(const zmk_studio_Request *req) {
    uint32_t behavior_id = req->subsystem.behaviors.request_type.get_behavior_details.behavior_id;
    const char *behavior_name = zmk_behavior_find_behavior_name_from_local_id(behavior_id);

    LOG_DBG("behavior_id %d, name %s", behavior_id, behavior_name);

    if (!behavior_name) {
        LOG_WRN("No behavior found for ID %d", behavior_id);
        return ZMK_RPC_SIMPLE_ERR(GENERIC);
    }

    const struct device *device = behavior_get_binding(behavior_name);

    struct zmk_behavior_ref *zbm = NULL;
    STRUCT_SECTION_FOREACH(zmk_behavior_ref, item) {
        if (item->device == device) {
            zbm = item;
            break;
        }
    }

    __ASSERT(zbm != NULL, "Can't find a device without also having metadata");

    struct behavior_parameter_metadata desc = {0};
    int ret = behavior_get_parameter_metadata(device, &desc);
    if (ret < 0) {
        LOG_DBG("Failed to fetch the metadata for %s! %d", zbm->metadata.display_name, ret);
    } else {
        LOG_DBG("Got metadata with %d sets", desc.sets_len);
    }

    zmk_behaviors_GetBehaviorDetailsResponse resp =
        zmk_behaviors_GetBehaviorDetailsResponse_init_zero;
    resp.id = behavior_id;
    resp.display_name.funcs.encode = encode_behavior_name;
    resp.display_name.arg = zbm;
    // The last label: ZMK's dtsi files put deprecated aliases first
    // ("inc_dec_cp: inc_dec_kp: enc_key_press"), and Export writes this label.
    const char *label = zbm->metadata.labels[0];
    for (int i = 1; label && zbm->metadata.labels[i]; i++) {
        label = zbm->metadata.labels[i];
    }
    resp.label.funcs.encode = encode_string_arg;
    resp.label.arg = (void *)label;
    resp.type.funcs.encode = encode_string_arg;
    resp.type.arg = (void *)zbm->metadata.type;

#if IS_ENABLED(CONFIG_ZMK_BEHAVIOR_CONFIG)
    resp.configurable = zmk_behavior_config_api(device) != NULL;
    if (resp.configurable) {
        const struct zmk_bcfg_common *common = zmk_behavior_config_common(device);
        resp.slot = zmk_behavior_config_is_slot(device);
        resp.in_use = common->in_use;
        resp.customized = zmk_behavior_config_is_customized(device);
        resp.name.funcs.encode = encode_string_arg;
        resp.name.arg = (void *)common->name;
    } else {
        resp.in_use = true;
    }
#else
    resp.in_use = true;
#endif

    state.sets = desc.sets;
    state.sets_len = desc.sets_len;

    resp.metadata.funcs.encode = encode_metadata_sets;
    resp.metadata.arg = &state;

    return BEHAVIOR_RESPONSE(get_behavior_details, resp);
}

#if IS_ENABLED(CONFIG_ZMK_BEHAVIOR_CONFIG)

// --- Runtime configuration (local addition, phase 3), see zmk/behavior_config.h ---

static const struct device *device_from_id(uint32_t id) {
    const char *name = zmk_behavior_find_behavior_name_from_local_id(id);
    return name ? behavior_get_binding(name) : NULL;
}

static zmk_behaviors_Binding binding_to_pb(const struct zmk_bcfg_binding *in) {
    return (zmk_behaviors_Binding){
        .behavior_id = in->behavior, .param1 = in->param1, .param2 = in->param2};
}

static struct zmk_bcfg_binding binding_from_pb(const zmk_behaviors_Binding *in) {
    return (struct zmk_bcfg_binding){
        .behavior = in->behavior_id, .param1 = in->param1, .param2 = in->param2};
}

static void config_to_pb(zmk_behaviors_BehaviorConfig *out, const struct zmk_bcfg *c) {
    switch (c->type) {
    case ZMK_BCFG_HOLD_TAP: {
        const struct zmk_bcfg_hold_tap *in = &c->hold_tap;
        zmk_behaviors_HoldTapConfig *ht = &out->config.hold_tap;
        out->which_config = zmk_behaviors_BehaviorConfig_hold_tap_tag;
        ht->tapping_term_ms = in->tapping_term_ms;
        ht->quick_tap_ms = in->quick_tap_ms;
        ht->require_prior_idle_ms = in->require_prior_idle_ms;
        ht->flavor = (zmk_behaviors_HoldTapFlavor)in->flavor;
        ht->hold_while_undecided = in->hold_while_undecided;
        ht->hold_while_undecided_linger = in->hold_while_undecided_linger;
        ht->retro_tap = in->retro_tap;
        ht->hold_trigger_on_release = in->hold_trigger_on_release;
        ht->hold_behavior_id = in->hold;
        ht->tap_behavior_id = in->tap;
        ht->hold_trigger_key_positions_count =
            MIN(in->positions_count, ARRAY_SIZE(ht->hold_trigger_key_positions));
        for (int i = 0; i < ht->hold_trigger_key_positions_count; i++) {
            ht->hold_trigger_key_positions[i] = in->positions[i];
        }
        break;
    }
    case ZMK_BCFG_MOD_MORPH: {
        zmk_behaviors_ModMorphConfig *mm = &out->config.mod_morph;
        out->which_config = zmk_behaviors_BehaviorConfig_mod_morph_tag;
        mm->has_normal = true;
        mm->normal = binding_to_pb(&c->mod_morph.normal);
        mm->has_morph = true;
        mm->morph = binding_to_pb(&c->mod_morph.morph);
        mm->mods = c->mod_morph.mods;
        mm->keep_mods = c->mod_morph.keep_mods;
        break;
    }
    case ZMK_BCFG_MACRO: {
        zmk_behaviors_MacroConfig *m = &out->config.macro;
        out->which_config = zmk_behaviors_BehaviorConfig_macro_tag;
        m->wait_ms = c->macro.wait_ms;
        m->tap_ms = c->macro.tap_ms;
        m->params = c->macro.params;
        m->steps_count = MIN(c->macro.count, ARRAY_SIZE(m->steps));
        for (int i = 0; i < m->steps_count; i++) {
            m->steps[i].type = (zmk_behaviors_MacroStepType)c->macro.steps[i].control;
            m->steps[i].has_binding = true;
            m->steps[i].binding = binding_to_pb(&c->macro.steps[i].binding);
        }
        break;
    }
    case ZMK_BCFG_TAP_DANCE: {
        zmk_behaviors_TapDanceConfig *td = &out->config.tap_dance;
        out->which_config = zmk_behaviors_BehaviorConfig_tap_dance_tag;
        td->tapping_term_ms = c->tap_dance.tapping_term_ms;
        td->bindings_count = MIN(c->tap_dance.count, ARRAY_SIZE(td->bindings));
        for (int i = 0; i < td->bindings_count; i++) {
            td->bindings[i] = binding_to_pb(&c->tap_dance.bindings[i]);
        }
        break;
    }
    case ZMK_BCFG_STICKY_KEY: {
        zmk_behaviors_StickyKeyConfig *sk = &out->config.sticky_key;
        out->which_config = zmk_behaviors_BehaviorConfig_sticky_key_tag;
        sk->release_after_ms = c->sticky_key.release_after_ms;
        sk->quick_release = c->sticky_key.quick_release;
        sk->lazy = c->sticky_key.lazy;
        sk->ignore_modifiers = c->sticky_key.ignore_modifiers;
        sk->behavior_id = c->sticky_key.behavior;
        break;
    }
    case ZMK_BCFG_CAPS_WORD: {
        zmk_behaviors_CapsWordConfig *cw = &out->config.caps_word;
        out->which_config = zmk_behaviors_BehaviorConfig_caps_word_tag;
        cw->mods = c->caps_word.mods;
        cw->continue_list_count = MIN(c->caps_word.count, ARRAY_SIZE(cw->continue_list));
        for (int i = 0; i < cw->continue_list_count; i++) {
            cw->continue_list[i] = c->caps_word.continuations[i];
        }
        break;
    }
    case ZMK_BCFG_KEY_REPEAT: {
        zmk_behaviors_KeyRepeatConfig *kr = &out->config.key_repeat;
        out->which_config = zmk_behaviors_BehaviorConfig_key_repeat_tag;
        kr->usage_pages_count = MIN(c->key_repeat.count, ARRAY_SIZE(kr->usage_pages));
        for (int i = 0; i < kr->usage_pages_count; i++) {
            kr->usage_pages[i] = c->key_repeat.usage_pages[i];
        }
        break;
    }
    default:
        break;
    }
}

static int config_from_pb(struct zmk_bcfg *c, const zmk_behaviors_BehaviorConfig *in) {
    memset(c, 0, sizeof(*c));

    switch (in->which_config) {
    case zmk_behaviors_BehaviorConfig_hold_tap_tag: {
        const zmk_behaviors_HoldTapConfig *ht = &in->config.hold_tap;
        struct zmk_bcfg_hold_tap *out = &c->hold_tap;
        c->type = ZMK_BCFG_HOLD_TAP;
        if (ht->tapping_term_ms > UINT16_MAX || ht->quick_tap_ms < -1 ||
            ht->quick_tap_ms > UINT16_MAX || ht->require_prior_idle_ms < -1 ||
            ht->require_prior_idle_ms > UINT16_MAX || ht->flavor > 3 ||
            ht->hold_trigger_key_positions_count > ZMK_BCFG_MAX_POSITIONS) {
            return -EINVAL;
        }
        out->tapping_term_ms = ht->tapping_term_ms;
        out->quick_tap_ms = ht->quick_tap_ms;
        out->require_prior_idle_ms = ht->require_prior_idle_ms;
        out->flavor = ht->flavor;
        out->hold_while_undecided = ht->hold_while_undecided;
        out->hold_while_undecided_linger = ht->hold_while_undecided_linger;
        out->retro_tap = ht->retro_tap;
        out->hold_trigger_on_release = ht->hold_trigger_on_release;
        out->hold = ht->hold_behavior_id;
        out->tap = ht->tap_behavior_id;
        out->positions_count = ht->hold_trigger_key_positions_count;
        for (int i = 0; i < out->positions_count; i++) {
            if (ht->hold_trigger_key_positions[i] > UINT8_MAX) {
                return -EINVAL;
            }
            out->positions[i] = ht->hold_trigger_key_positions[i];
        }
        return 0;
    }
    case zmk_behaviors_BehaviorConfig_mod_morph_tag: {
        const zmk_behaviors_ModMorphConfig *mm = &in->config.mod_morph;
        c->type = ZMK_BCFG_MOD_MORPH;
        if (mm->mods > UINT8_MAX || mm->keep_mods > UINT8_MAX) {
            return -EINVAL;
        }
        c->mod_morph.normal = binding_from_pb(&mm->normal);
        c->mod_morph.morph = binding_from_pb(&mm->morph);
        c->mod_morph.mods = mm->mods;
        c->mod_morph.keep_mods = mm->keep_mods;
        return 0;
    }
    case zmk_behaviors_BehaviorConfig_macro_tag: {
        const zmk_behaviors_MacroConfig *m = &in->config.macro;
        c->type = ZMK_BCFG_MACRO;
        if (m->wait_ms > UINT16_MAX || m->tap_ms > UINT16_MAX ||
            m->steps_count > ZMK_BCFG_MAX_MACRO_STEPS) {
            return -EINVAL;
        }
        c->macro.wait_ms = m->wait_ms;
        c->macro.tap_ms = m->tap_ms;
        c->macro.params = m->params;
        c->macro.count = m->steps_count;
        for (int i = 0; i < m->steps_count; i++) {
            c->macro.steps[i].control = m->steps[i].type;
            c->macro.steps[i].binding = binding_from_pb(&m->steps[i].binding);
        }
        return 0;
    }
    case zmk_behaviors_BehaviorConfig_tap_dance_tag: {
        const zmk_behaviors_TapDanceConfig *td = &in->config.tap_dance;
        c->type = ZMK_BCFG_TAP_DANCE;
        if (td->tapping_term_ms > UINT16_MAX ||
            td->bindings_count > ZMK_BCFG_MAX_TAP_DANCE_BINDINGS) {
            return -EINVAL;
        }
        c->tap_dance.tapping_term_ms = td->tapping_term_ms;
        c->tap_dance.count = td->bindings_count;
        for (int i = 0; i < td->bindings_count; i++) {
            c->tap_dance.bindings[i] = binding_from_pb(&td->bindings[i]);
        }
        return 0;
    }
    case zmk_behaviors_BehaviorConfig_sticky_key_tag: {
        const zmk_behaviors_StickyKeyConfig *sk = &in->config.sticky_key;
        c->type = ZMK_BCFG_STICKY_KEY;
        c->sticky_key.release_after_ms = sk->release_after_ms;
        c->sticky_key.quick_release = sk->quick_release;
        c->sticky_key.lazy = sk->lazy;
        c->sticky_key.ignore_modifiers = sk->ignore_modifiers;
        c->sticky_key.behavior = sk->behavior_id;
        return 0;
    }
    case zmk_behaviors_BehaviorConfig_caps_word_tag: {
        const zmk_behaviors_CapsWordConfig *cw = &in->config.caps_word;
        c->type = ZMK_BCFG_CAPS_WORD;
        if (cw->mods > UINT8_MAX || cw->continue_list_count > ZMK_BCFG_MAX_CONTINUATIONS) {
            return -EINVAL;
        }
        c->caps_word.mods = cw->mods;
        c->caps_word.count = cw->continue_list_count;
        for (int i = 0; i < cw->continue_list_count; i++) {
            c->caps_word.continuations[i] = cw->continue_list[i];
        }
        return 0;
    }
    case zmk_behaviors_BehaviorConfig_key_repeat_tag: {
        const zmk_behaviors_KeyRepeatConfig *kr = &in->config.key_repeat;
        c->type = ZMK_BCFG_KEY_REPEAT;
        if (kr->usage_pages_count > ZMK_BCFG_MAX_USAGE_PAGES) {
            return -EINVAL;
        }
        c->key_repeat.count = kr->usage_pages_count;
        for (int i = 0; i < kr->usage_pages_count; i++) {
            if (kr->usage_pages[i] > UINT16_MAX) {
                return -EINVAL;
            }
            c->key_repeat.usage_pages[i] = kr->usage_pages[i];
        }
        return 0;
    }
    default:
        return -EINVAL;
    }
}

zmk_studio_Response get_config(const zmk_studio_Request *req) {
    const zmk_behaviors_GetBehaviorConfigRequest *r =
        &req->subsystem.behaviors.request_type.get_config;
    static struct zmk_bcfg cfg;
    const struct device *dev = device_from_id(r->behavior_id);
    const struct zmk_bcfg_common *common = zmk_behavior_config_common(dev);
    if (!common) {
        return ZMK_RPC_SIMPLE_ERR(GENERIC);
    }

    zmk_behavior_config_get(dev, &cfg, r->defaults);
    zmk_behaviors_BehaviorConfig resp = zmk_behaviors_BehaviorConfig_init_zero;
    config_to_pb(&resp, &cfg);
    if (r->defaults) {
        resp.in_use = !zmk_behavior_config_is_slot(dev);
    } else {
        strlcpy(resp.name, common->name, sizeof(resp.name));
        resp.in_use = common->in_use;
    }
    return BEHAVIOR_RESPONSE(get_config, resp);
}

static zmk_behaviors_SetBehaviorConfigResult set_result(int ret) {
    switch (ret) {
    case 0:
        return zmk_behaviors_SetBehaviorConfigResult_SET_BEHAVIOR_CONFIG_OK;
    case -ENOTSUP:
        return zmk_behaviors_SetBehaviorConfigResult_SET_BEHAVIOR_CONFIG_ERR_NOT_CONFIGURABLE;
    case -EINVAL:
        return zmk_behaviors_SetBehaviorConfigResult_SET_BEHAVIOR_CONFIG_ERR_INVALID;
    case -ENOENT:
        return zmk_behaviors_SetBehaviorConfigResult_SET_BEHAVIOR_CONFIG_ERR_UNKNOWN_BEHAVIOR;
    case -ELOOP:
        return zmk_behaviors_SetBehaviorConfigResult_SET_BEHAVIOR_CONFIG_ERR_LOOP;
    case -EBUSY:
        return zmk_behaviors_SetBehaviorConfigResult_SET_BEHAVIOR_CONFIG_ERR_IN_USE;
    default:
        return zmk_behaviors_SetBehaviorConfigResult_SET_BEHAVIOR_CONFIG_ERR_GENERIC;
    }
}

zmk_studio_Response set_config(const zmk_studio_Request *req) {
    const zmk_behaviors_SetBehaviorConfigRequest *r =
        &req->subsystem.behaviors.request_type.set_config;
    static struct zmk_bcfg cfg;
    const struct device *dev = device_from_id(r->behavior_id);

    int ret;
    if (!zmk_behavior_config_api(dev)) {
        ret = -ENOTSUP;
    } else if (!r->has_config || config_from_pb(&cfg, &r->config) < 0) {
        ret = -EINVAL;
    } else {
        ret = zmk_behavior_config_set(dev, &cfg, r->config.name, r->config.in_use);
    }

    if (ret == 0) {
        raise_zmk_studio_rpc_notification((struct zmk_studio_rpc_notification){
            .notification = ZMK_RPC_NOTIFICATION(keymap, unsaved_changes_status_changed, true)});
    }
    return BEHAVIOR_RESPONSE(set_config, set_result(ret));
}

ZMK_RPC_SUBSYSTEM_HANDLER(behaviors, get_config, ZMK_STUDIO_RPC_HANDLER_SECURED);
ZMK_RPC_SUBSYSTEM_HANDLER(behaviors, set_config, ZMK_STUDIO_RPC_HANDLER_SECURED);

static int behaviors_settings_reset(void) { return zmk_behavior_config_reset_settings(); }

ZMK_RPC_SUBSYSTEM_SETTINGS_RESET(behaviors, behaviors_settings_reset);

#endif // IS_ENABLED(CONFIG_ZMK_BEHAVIOR_CONFIG)

ZMK_RPC_SUBSYSTEM_HANDLER(behaviors, list_all_behaviors, ZMK_STUDIO_RPC_HANDLER_UNSECURED);
ZMK_RPC_SUBSYSTEM_HANDLER(behaviors, get_behavior_details, ZMK_STUDIO_RPC_HANDLER_SECURED);
