/*
 * Copyright (c) 2021 The ZMK Contributors
 *
 * SPDX-License-Identifier: MIT
 */

#define DT_DRV_COMPAT zmk_behavior_key_repeat

#include <zephyr/device.h>
#include <drivers/behavior.h>
#include <zephyr/logging/log.h>
#include <zmk/behavior.h>
#include <zmk/behavior_config.h>
#include <zmk/hid.h>

#include <zmk/event_manager.h>
#include <zmk/events/keycode_state_changed.h>

LOG_MODULE_DECLARE(zmk, CONFIG_ZMK_LOG_LEVEL);

#if DT_HAS_COMPAT_STATUS_OKAY(DT_DRV_COMPAT)

// Local change: the config lives in RAM (dev->config points to a copy of the devicetree
// defaults) so the management app can change it at runtime, see zmk/behavior_config.h.
struct behavior_key_repeat_config {
    uint8_t index;
    uint8_t usage_pages_count;
    uint16_t usage_pages[ZMK_BCFG_MAX_USAGE_PAGES];
};

struct behavior_key_repeat_data {
    struct zmk_bcfg_common common; // must stay first
    const struct behavior_key_repeat_config *defaults;
    struct zmk_keycode_state_changed last_keycode_pressed;
    struct zmk_keycode_state_changed current_keycode_pressed;
};

static int on_key_repeat_binding_pressed(struct zmk_behavior_binding *binding,
                                         struct zmk_behavior_binding_event event) {
    const struct device *dev = zmk_behavior_get_binding(binding->behavior_dev);
    struct behavior_key_repeat_data *data = dev->data;

    if (data->last_keycode_pressed.usage_page == 0) {
        return ZMK_BEHAVIOR_OPAQUE;
    }

    memcpy(&data->current_keycode_pressed, &data->last_keycode_pressed,
           sizeof(struct zmk_keycode_state_changed));
    data->current_keycode_pressed.timestamp = k_uptime_get();

    raise_zmk_keycode_state_changed(data->current_keycode_pressed);

    return ZMK_BEHAVIOR_OPAQUE;
}

static int on_key_repeat_binding_released(struct zmk_behavior_binding *binding,
                                          struct zmk_behavior_binding_event event) {
    const struct device *dev = zmk_behavior_get_binding(binding->behavior_dev);
    struct behavior_key_repeat_data *data = dev->data;

    if (data->current_keycode_pressed.usage_page == 0) {
        return ZMK_BEHAVIOR_OPAQUE;
    }

    data->current_keycode_pressed.timestamp = k_uptime_get();
    data->current_keycode_pressed.state = false;

    raise_zmk_keycode_state_changed(data->current_keycode_pressed);
    return ZMK_BEHAVIOR_OPAQUE;
}

#if IS_ENABLED(CONFIG_ZMK_BEHAVIOR_CONFIG)

static int key_repeat_config_get(const struct device *dev, struct zmk_bcfg *out, bool defaults) {
    const struct behavior_key_repeat_data *data = dev->data;
    const struct behavior_key_repeat_config *cfg = defaults ? data->defaults : dev->config;

    out->type = ZMK_BCFG_KEY_REPEAT;
    out->key_repeat.count = MIN(cfg->usage_pages_count, ZMK_BCFG_MAX_USAGE_PAGES);
    memcpy(out->key_repeat.usage_pages, cfg->usage_pages,
           out->key_repeat.count * sizeof(cfg->usage_pages[0]));
    return 0;
}

static int key_repeat_config_set(const struct device *dev, const struct zmk_bcfg *in) {
    struct behavior_key_repeat_config *cfg = (struct behavior_key_repeat_config *)dev->config;
    uint8_t count = MIN(in->key_repeat.count, ZMK_BCFG_MAX_USAGE_PAGES);

    memcpy(cfg->usage_pages, in->key_repeat.usage_pages, count * sizeof(cfg->usage_pages[0]));
    cfg->usage_pages_count = count;
    return 0;
}

static const struct zmk_bcfg_driver_api key_repeat_config_api = {
    .get = key_repeat_config_get,
    .set = key_repeat_config_set,
};

#endif // IS_ENABLED(CONFIG_ZMK_BEHAVIOR_CONFIG)

static int behavior_key_repeat_init(const struct device *dev) {
    const struct behavior_key_repeat_data *data = dev->data;
    *(struct behavior_key_repeat_config *)dev->config = *data->defaults;
    return 0;
}

static const struct behavior_driver_api behavior_key_repeat_driver_api = {
    .binding_pressed = on_key_repeat_binding_pressed,
    .binding_released = on_key_repeat_binding_released,
#if IS_ENABLED(CONFIG_ZMK_BEHAVIOR_METADATA)
    .get_parameter_metadata = zmk_behavior_get_empty_param_metadata,
#endif // IS_ENABLED(CONFIG_ZMK_BEHAVIOR_METADATA)
#if IS_ENABLED(CONFIG_ZMK_BEHAVIOR_CONFIG)
    .config = &key_repeat_config_api,
#endif
};

static int key_repeat_keycode_state_changed_listener(const zmk_event_t *eh);

ZMK_LISTENER(behavior_key_repeat, key_repeat_keycode_state_changed_listener);
ZMK_SUBSCRIPTION(behavior_key_repeat, zmk_keycode_state_changed);

#define GET_DEV(inst) DEVICE_DT_INST_GET(inst),
static const struct device *devs[] = {DT_INST_FOREACH_STATUS_OKAY(GET_DEV)};

static int key_repeat_keycode_state_changed_listener(const zmk_event_t *eh) {
    struct zmk_keycode_state_changed *ev = as_zmk_keycode_state_changed(eh);
    if (ev == NULL || !ev->state) {
        return ZMK_EV_EVENT_BUBBLE;
    }

    for (int i = 0; i < ARRAY_SIZE(devs); i++) {
        const struct device *dev = devs[i];

        struct behavior_key_repeat_data *data = dev->data;
        const struct behavior_key_repeat_config *config = dev->config;

        for (int u = 0; u < config->usage_pages_count; u++) {
            if (config->usage_pages[u] == ev->usage_page) {
                memcpy(&data->last_keycode_pressed, ev, sizeof(struct zmk_keycode_state_changed));
                data->last_keycode_pressed.implicit_modifiers |= zmk_hid_get_explicit_mods();
                break;
            }
        }
    }

    return ZMK_EV_EVENT_BUBBLE;
}

#define KR_INST(n)                                                                                 \
    BUILD_ASSERT(DT_INST_PROP_LEN(n, usage_pages) <= ZMK_BCFG_MAX_USAGE_PAGES,                     \
                 "Key repeat has too many usage pages");                                           \
    static const struct behavior_key_repeat_config behavior_key_repeat_defaults_##n = {            \
        .usage_pages = DT_INST_PROP(n, usage_pages),                                               \
        .usage_pages_count = DT_INST_PROP_LEN(n, usage_pages),                                     \
    };                                                                                             \
    static struct behavior_key_repeat_config behavior_key_repeat_config_##n;                       \
    static struct behavior_key_repeat_data behavior_key_repeat_data_##n = {                        \
        .defaults = &behavior_key_repeat_defaults_##n};                                            \
    BEHAVIOR_DT_INST_DEFINE(n, behavior_key_repeat_init, NULL, &behavior_key_repeat_data_##n,      \
                            &behavior_key_repeat_config_##n, POST_KERNEL,                          \
                            CONFIG_KERNEL_INIT_PRIORITY_DEFAULT, &behavior_key_repeat_driver_api);

DT_INST_FOREACH_STATUS_OKAY(KR_INST)

#endif
