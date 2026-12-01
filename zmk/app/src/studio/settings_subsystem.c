/*
 * Copyright (c) 2026 The ZMK Contributors
 *
 * SPDX-License-Identifier: MIT
 */

// Device settings for the management app (phase 5): the runtime .conf options (both halves, see
// zmk/device_config.h), the lighting state and the Bluetooth profiles.

#include <zephyr/logging/log.h>
LOG_MODULE_DECLARE(zmk_studio, CONFIG_ZMK_STUDIO_LOG_LEVEL);

#include <string.h>
#include <zmk/device_config.h>
#include <zmk/endpoints.h>
#include <zmk/studio/rpc.h>

#if IS_ENABLED(CONFIG_ZMK_BLE)
#include <zephyr/bluetooth/addr.h>
#include <zmk/ble.h>
#endif
#if IS_ENABLED(CONFIG_ZMK_USB)
#include <zmk/usb.h>
#endif
#if IS_ENABLED(CONFIG_ZMK_RGB_UNDERGLOW)
#include <zmk/rgb_underglow.h>
#endif
#if IS_ENABLED(CONFIG_ZMK_BACKLIGHT)
#include <zmk/backlight.h>
#endif

ZMK_RPC_SUBSYSTEM(settings)

#define SETTINGS_RESPONSE(type, ...) ZMK_RPC_RESPONSE(settings, type, __VA_ARGS__)

static zmk_settings_SetResult set_result(int ret) {
    switch (ret) {
    case 0:
        return zmk_settings_SetResult_SET_OK;
    case -EINVAL:
        return zmk_settings_SetResult_SET_ERR_INVALID;
    case -ENOTSUP:
    case -ENODEV:
        return zmk_settings_SetResult_SET_ERR_NOT_SUPPORTED;
    default:
        return zmk_settings_SetResult_SET_ERR_GENERIC;
    }
}

static zmk_settings_Settings to_proto(const struct zmk_device_config *c) {
    return (zmk_settings_Settings){
        .idle_seconds = c->idle_s,
        .sleep_minutes = c->sleep_min,
        .debounce_press_ms = c->debounce_press_ms,
        .debounce_release_ms = c->debounce_release_ms,
        .battery_interval_seconds = c->battery_interval_s,
        .battery_bar_ms = c->battery_bar_ms,
        .underglow_off_idle = c->flags & ZMK_DCFG_UNDERGLOW_OFF_IDLE,
        .underglow_off_battery = c->flags & ZMK_DCFG_UNDERGLOW_OFF_USB,
        .underglow_brightness_min = c->underglow_brt_min,
        .underglow_brightness_max = c->underglow_brt_max,
        .underglow_hue_step = c->underglow_hue_step,
        .underglow_saturation_step = c->underglow_sat_step,
        .underglow_brightness_step = c->underglow_brt_step,
        .backlight_off_idle = c->flags & ZMK_DCFG_BACKLIGHT_OFF_IDLE,
        .backlight_off_battery = c->flags & ZMK_DCFG_BACKLIGHT_OFF_USB,
        .backlight_brightness_step = c->backlight_brt_step,
    };
}

// -EINVAL for values that do not fit the record's fields (validate checks the ranges).
static int from_proto(const zmk_settings_Settings *s, struct zmk_device_config *c) {
    if (s->idle_seconds > UINT16_MAX || s->sleep_minutes > UINT16_MAX ||
        s->battery_interval_seconds > UINT16_MAX || s->battery_bar_ms > UINT16_MAX ||
        s->debounce_press_ms > UINT8_MAX || s->debounce_release_ms > UINT8_MAX ||
        s->underglow_brightness_min > UINT8_MAX || s->underglow_brightness_max > UINT8_MAX ||
        s->underglow_hue_step > UINT8_MAX || s->underglow_saturation_step > UINT8_MAX ||
        s->underglow_brightness_step > UINT8_MAX || s->backlight_brightness_step > UINT8_MAX) {
        return -EINVAL;
    }
    *c = (struct zmk_device_config){
        .idle_s = s->idle_seconds,
        .sleep_min = s->sleep_minutes,
        .battery_interval_s = s->battery_interval_seconds,
        .battery_bar_ms = s->battery_bar_ms,
        .debounce_press_ms = s->debounce_press_ms,
        .debounce_release_ms = s->debounce_release_ms,
        .underglow_brt_min = s->underglow_brightness_min,
        .underglow_brt_max = s->underglow_brightness_max,
        .underglow_hue_step = s->underglow_hue_step,
        .underglow_sat_step = s->underglow_saturation_step,
        .underglow_brt_step = s->underglow_brightness_step,
        .backlight_brt_step = s->backlight_brightness_step,
        .flags = (s->underglow_off_idle ? ZMK_DCFG_UNDERGLOW_OFF_IDLE : 0) |
                 (s->underglow_off_battery ? ZMK_DCFG_UNDERGLOW_OFF_USB : 0) |
                 (s->backlight_off_idle ? ZMK_DCFG_BACKLIGHT_OFF_IDLE : 0) |
                 (s->backlight_off_battery ? ZMK_DCFG_BACKLIGHT_OFF_USB : 0),
    };
    return 0;
}

static void raise_unsaved(void) {
    raise_zmk_studio_rpc_notification((struct zmk_studio_rpc_notification){
        .notification = ZMK_RPC_NOTIFICATION(keymap, unsaved_changes_status_changed, true)});
}

static zmk_studio_Response get_settings(const zmk_studio_Request *req) {
    zmk_settings_GetSettingsResponse resp = zmk_settings_GetSettingsResponse_init_zero;
    struct zmk_device_config cfg;

    resp.has_current = true;
    resp.current = to_proto(zmk_device_config());
    zmk_device_config_defaults(&cfg);
    resp.has_defaults = true;
    resp.defaults = to_proto(&cfg);
    if (zmk_device_config_peripheral(&cfg) == 0) {
        resp.has_right = true;
        resp.right = to_proto(&cfg);
    }

#if IS_ENABLED(CONFIG_ZMK_RGB_UNDERGLOW)
    struct zmk_underglow_settings ug;
    if (zmk_rgb_underglow_get_settings(&ug) == 0) {
        resp.has_underglow = true;
        resp.underglow = (zmk_settings_Underglow){
            .on = ug.on,
            .effect = ug.effect,
            .hue = ug.hue,
            .saturation = ug.saturation,
            .brightness = ug.brightness,
            .speed = ug.speed,
        };
    }
#endif
#if IS_ENABLED(CONFIG_ZMK_BACKLIGHT)
    struct zmk_backlight_settings bl;
    if (zmk_backlight_get_settings(&bl) == 0) {
        resp.has_backlight = true;
        resp.backlight = (zmk_settings_Backlight){.on = bl.on, .brightness = bl.brightness};
    }
#endif

    resp.has_features = true;
    resp.features = (zmk_settings_Features){
        .sleep = IS_ENABLED(CONFIG_ZMK_SLEEP),
        .underglow = IS_ENABLED(CONFIG_ZMK_RGB_UNDERGLOW),
        .backlight = IS_ENABLED(CONFIG_ZMK_BACKLIGHT),
        .battery = IS_ENABLED(CONFIG_ZMK_BATTERY_REPORTING),
        .split = IS_ENABLED(CONFIG_ZMK_SPLIT_BLE) && IS_ENABLED(CONFIG_ZMK_SPLIT_ROLE_CENTRAL),
        .underglow_effects =
            COND_CODE_1(IS_ENABLED(CONFIG_ZMK_RGB_UNDERGLOW), (ZMK_RGB_UNDERGLOW_EFFECT_COUNT), (0)),
    };

    return SETTINGS_RESPONSE(get_settings, resp);
}

static zmk_studio_Response set_settings(const zmk_studio_Request *req) {
    struct zmk_device_config cfg;
    int ret = from_proto(&req->subsystem.settings.request_type.set_settings, &cfg);
    if (ret == 0) {
        ret = zmk_device_config_set(&cfg);
    }
    if (ret == 0 && zmk_device_config_unsaved()) {
        raise_unsaved();
    }
    return SETTINGS_RESPONSE(set_settings, set_result(ret));
}

static zmk_studio_Response set_underglow(const zmk_studio_Request *req) {
    const zmk_settings_Underglow *u = &req->subsystem.settings.request_type.set_underglow;
    int ret = -EINVAL;
    if (u->hue <= UINT16_MAX && u->saturation <= UINT8_MAX && u->brightness <= UINT8_MAX &&
        u->speed <= UINT8_MAX && u->effect <= UINT8_MAX) {
        struct zmk_underglow_settings s = {
            .hue = u->hue,
            .saturation = u->saturation,
            .brightness = u->brightness,
            .speed = u->speed,
            .effect = u->effect,
            .on = u->on,
        };
        ret = zmk_device_config_set_underglow(&s);
    }
    return SETTINGS_RESPONSE(set_underglow, set_result(ret));
}

static zmk_studio_Response set_backlight(const zmk_studio_Request *req) {
    const zmk_settings_Backlight *b = &req->subsystem.settings.request_type.set_backlight;
    int ret = -EINVAL;
    if (b->brightness <= UINT8_MAX) {
        struct zmk_backlight_settings s = {.brightness = b->brightness, .on = b->on};
        ret = zmk_device_config_set_backlight(&s);
    }
    return SETTINGS_RESPONSE(set_backlight, set_result(ret));
}

static zmk_studio_Response get_profiles(const zmk_studio_Request *req) {
    zmk_settings_ProfilesResponse resp = zmk_settings_ProfilesResponse_init_zero;
#if IS_ENABLED(CONFIG_ZMK_BLE)
    for (int i = 0; i < ARRAY_SIZE(resp.profiles); i++) {
        const char *name = zmk_ble_profile_name(i);
        if (!name) {
            break;
        }
        zmk_settings_Profile *p = &resp.profiles[resp.profiles_count++];
        p->index = i;
        strncpy(p->name, name, sizeof(p->name) - 1);
        p->paired = !zmk_ble_profile_is_open(i);
        p->connected = zmk_ble_profile_is_connected(i);
        if (p->paired) {
            bt_addr_to_str(&zmk_ble_profile_address(i)->a, p->address, sizeof(p->address));
        }
    }
    resp.active = zmk_ble_active_profile_index();
#endif
    resp.output = zmk_endpoint_get_preferred_transport() == ZMK_TRANSPORT_BLE
                      ? zmk_settings_Output_OUTPUT_BLE
                      : zmk_settings_Output_OUTPUT_USB;
#if IS_ENABLED(CONFIG_ZMK_USB)
    resp.usb_ready = zmk_usb_is_hid_ready();
#endif
    return SETTINGS_RESPONSE(get_profiles, resp);
}

static zmk_studio_Response select_profile(const zmk_studio_Request *req) {
    int ret = -ENOTSUP;
#if IS_ENABLED(CONFIG_ZMK_BLE)
    uint32_t index = req->subsystem.settings.request_type.select_profile;
    ret = index > UINT8_MAX ? -EINVAL : zmk_ble_prof_select(index);
    ret = ret > 0 ? 0 : ret; // 1: already selected
#endif
    return SETTINGS_RESPONSE(select_profile, set_result(ret));
}

static zmk_studio_Response clear_profile(const zmk_studio_Request *req) {
    int ret = -ENOTSUP;
#if IS_ENABLED(CONFIG_ZMK_BLE)
    uint32_t index = req->subsystem.settings.request_type.clear_profile;
    ret = index > UINT8_MAX ? -EINVAL : zmk_ble_clear_profile(index);
#endif
    return SETTINGS_RESPONSE(clear_profile, set_result(ret));
}

static zmk_studio_Response rename_profile(const zmk_studio_Request *req) {
    int ret = -ENOTSUP;
#if IS_ENABLED(CONFIG_ZMK_BLE)
    const zmk_settings_RenameProfile *r = &req->subsystem.settings.request_type.rename_profile;
    ret = r->index > UINT8_MAX ? -EINVAL : zmk_ble_set_profile_name(r->index, r->name);
#endif
    return SETTINGS_RESPONSE(rename_profile, set_result(ret));
}

static zmk_studio_Response select_output(const zmk_studio_Request *req) {
    zmk_settings_Output out = req->subsystem.settings.request_type.select_output;
    int ret = -EINVAL;
    if (out == zmk_settings_Output_OUTPUT_USB) {
        ret = zmk_endpoint_set_preferred_transport(ZMK_TRANSPORT_USB);
    } else if (out == zmk_settings_Output_OUTPUT_BLE) {
        ret = zmk_endpoint_set_preferred_transport(ZMK_TRANSPORT_BLE);
    }
    return SETTINGS_RESPONSE(select_output, set_result(ret));
}

ZMK_RPC_SUBSYSTEM_HANDLER(settings, get_settings, ZMK_STUDIO_RPC_HANDLER_UNSECURED);
ZMK_RPC_SUBSYSTEM_HANDLER(settings, set_settings, ZMK_STUDIO_RPC_HANDLER_SECURED);
ZMK_RPC_SUBSYSTEM_HANDLER(settings, set_underglow, ZMK_STUDIO_RPC_HANDLER_SECURED);
ZMK_RPC_SUBSYSTEM_HANDLER(settings, set_backlight, ZMK_STUDIO_RPC_HANDLER_SECURED);
ZMK_RPC_SUBSYSTEM_HANDLER(settings, get_profiles, ZMK_STUDIO_RPC_HANDLER_UNSECURED);
ZMK_RPC_SUBSYSTEM_HANDLER(settings, select_profile, ZMK_STUDIO_RPC_HANDLER_SECURED);
ZMK_RPC_SUBSYSTEM_HANDLER(settings, clear_profile, ZMK_STUDIO_RPC_HANDLER_SECURED);
ZMK_RPC_SUBSYSTEM_HANDLER(settings, rename_profile, ZMK_STUDIO_RPC_HANDLER_SECURED);
ZMK_RPC_SUBSYSTEM_HANDLER(settings, select_output, ZMK_STUDIO_RPC_HANDLER_SECURED);

static int settings_settings_reset(void) { return zmk_device_config_reset_settings(); }

ZMK_RPC_SUBSYSTEM_SETTINGS_RESET(settings, settings_settings_reset);
