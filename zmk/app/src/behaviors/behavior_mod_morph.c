/*
 * Copyright (c) 2020 The ZMK Contributors
 *
 * SPDX-License-Identifier: MIT
 */

#define DT_DRV_COMPAT zmk_behavior_mod_morph

#include <zephyr/device.h>
#include <drivers/behavior.h>
#include <zephyr/logging/log.h>
#include <zmk/behavior.h>
#include <zmk/behavior_config.h>

#include <zmk/matrix.h>
#include <zmk/endpoints.h>
#include <zmk/event_manager.h>
#include <zmk/events/position_state_changed.h>
#include <zmk/events/keycode_state_changed.h>
#include <zmk/events/modifiers_state_changed.h>
#include <zmk/hid.h>

LOG_MODULE_DECLARE(zmk, CONFIG_ZMK_LOG_LEVEL);

#if DT_HAS_COMPAT_STATUS_OKAY(DT_DRV_COMPAT)

// Local change: the config lives in RAM (dev->config points to a copy of the devicetree
// defaults) so the management app can change it at runtime, see zmk/behavior_config.h.
struct behavior_mod_morph_config {
    struct zmk_behavior_binding normal_binding;
    struct zmk_behavior_binding morph_binding;
    zmk_mod_flags_t mods;
    zmk_mod_flags_t masked_mods;
};

struct behavior_mod_morph_data {
    struct zmk_bcfg_common common; // must stay first
    const struct behavior_mod_morph_config *defaults;
    // A copy, so a config change while the key is held releases what was pressed.
    struct zmk_behavior_binding pressed_binding;
    bool pressed;
};

static int on_mod_morph_binding_pressed(struct zmk_behavior_binding *binding,
                                        struct zmk_behavior_binding_event event) {
    const struct device *dev = zmk_behavior_get_binding(binding->behavior_dev);
    const struct behavior_mod_morph_config *cfg = dev->config;
    struct behavior_mod_morph_data *data = dev->data;

    if (data->pressed) {
        LOG_ERR("Can't press the same mod-morph twice");
        return -ENOTSUP;
    }

    if (zmk_hid_get_explicit_mods() & cfg->mods) {
        zmk_hid_masked_modifiers_set(cfg->masked_mods);
        data->pressed_binding = cfg->morph_binding;
    } else {
        data->pressed_binding = cfg->normal_binding;
    }
    data->pressed = true;
    return zmk_behavior_invoke_binding(&data->pressed_binding, event, true);
}

static int on_mod_morph_binding_released(struct zmk_behavior_binding *binding,
                                         struct zmk_behavior_binding_event event) {
    const struct device *dev = zmk_behavior_get_binding(binding->behavior_dev);
    struct behavior_mod_morph_data *data = dev->data;

    if (!data->pressed) {
        LOG_ERR("Mod-morph already released");
        return -ENOTSUP;
    }

    struct zmk_behavior_binding pressed_binding = data->pressed_binding;
    data->pressed = false;
    int err;
    err = zmk_behavior_invoke_binding(&pressed_binding, event, false);
    zmk_hid_masked_modifiers_clear();
    return err;
}

#if IS_ENABLED(CONFIG_ZMK_BEHAVIOR_CONFIG)

static int mod_morph_config_get(const struct device *dev, struct zmk_bcfg *out, bool defaults) {
    const struct behavior_mod_morph_data *data = dev->data;
    const struct behavior_mod_morph_config *cfg = defaults ? data->defaults : dev->config;

    out->type = ZMK_BCFG_MOD_MORPH;
    zmk_bcfg_binding_from(&out->mod_morph.normal, &cfg->normal_binding);
    zmk_bcfg_binding_from(&out->mod_morph.morph, &cfg->morph_binding);
    out->mod_morph.mods = cfg->mods;
    out->mod_morph.keep_mods = cfg->mods & ~cfg->masked_mods;
    return 0;
}

static int mod_morph_config_set(const struct device *dev, const struct zmk_bcfg *in) {
    struct behavior_mod_morph_config *cfg = (struct behavior_mod_morph_config *)dev->config;
    struct zmk_behavior_binding normal, morph;
    int ret = zmk_bcfg_binding_to(&normal, &in->mod_morph.normal);
    if (ret == 0) {
        ret = zmk_bcfg_binding_to(&morph, &in->mod_morph.morph);
    }
    if (ret < 0) {
        return ret;
    }

    cfg->normal_binding = normal;
    cfg->morph_binding = morph;
    cfg->mods = in->mod_morph.mods;
    cfg->masked_mods = in->mod_morph.mods & ~in->mod_morph.keep_mods;
    return 0;
}

static const struct zmk_bcfg_driver_api mod_morph_config_api = {
    .get = mod_morph_config_get,
    .set = mod_morph_config_set,
};

#endif // IS_ENABLED(CONFIG_ZMK_BEHAVIOR_CONFIG)

static int behavior_mod_morph_init(const struct device *dev) {
    const struct behavior_mod_morph_data *data = dev->data;
    *(struct behavior_mod_morph_config *)dev->config = *data->defaults;
    return 0;
}

static const struct behavior_driver_api behavior_mod_morph_driver_api = {
    .binding_pressed = on_mod_morph_binding_pressed,
    .binding_released = on_mod_morph_binding_released,
#if IS_ENABLED(CONFIG_ZMK_BEHAVIOR_METADATA)
    .get_parameter_metadata = zmk_behavior_get_empty_param_metadata,
#endif // IS_ENABLED(CONFIG_ZMK_BEHAVIOR_METADATA)
#if IS_ENABLED(CONFIG_ZMK_BEHAVIOR_CONFIG)
    .config = &mod_morph_config_api,
#endif
};

#define _TRANSFORM_ENTRY(idx, node)                                                                \
    {                                                                                              \
        .behavior_dev = DEVICE_DT_NAME(DT_INST_PHANDLE_BY_IDX(node, bindings, idx)),               \
        .param1 = COND_CODE_0(DT_INST_PHA_HAS_CELL_AT_IDX(node, bindings, idx, param1), (0),       \
                              (DT_INST_PHA_BY_IDX(node, bindings, idx, param1))),                  \
        .param2 = COND_CODE_0(DT_INST_PHA_HAS_CELL_AT_IDX(node, bindings, idx, param2), (0),       \
                              (DT_INST_PHA_BY_IDX(node, bindings, idx, param2))),                  \
    }

#define KP_INST(n)                                                                                 \
    static const struct behavior_mod_morph_config behavior_mod_morph_defaults_##n = {              \
        .normal_binding = _TRANSFORM_ENTRY(0, n),                                                  \
        .morph_binding = _TRANSFORM_ENTRY(1, n),                                                   \
        .mods = DT_INST_PROP(n, mods),                                                             \
        .masked_mods = COND_CODE_0(DT_INST_NODE_HAS_PROP(n, keep_mods), (DT_INST_PROP(n, mods)),   \
                                   (DT_INST_PROP(n, mods) & ~DT_INST_PROP(n, keep_mods))),         \
    };                                                                                             \
    static struct behavior_mod_morph_config behavior_mod_morph_config_##n;                         \
    static struct behavior_mod_morph_data behavior_mod_morph_data_##n = {                          \
        .defaults = &behavior_mod_morph_defaults_##n};                                             \
    BEHAVIOR_DT_INST_DEFINE(n, behavior_mod_morph_init, NULL, &behavior_mod_morph_data_##n,        \
                            &behavior_mod_morph_config_##n, POST_KERNEL,                           \
                            CONFIG_KERNEL_INIT_PRIORITY_DEFAULT, &behavior_mod_morph_driver_api);

DT_INST_FOREACH_STATUS_OKAY(KP_INST)

#endif
