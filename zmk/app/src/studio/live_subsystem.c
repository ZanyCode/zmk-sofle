/*
 * Copyright (c) 2026 The ZMK Contributors
 *
 * SPDX-License-Identifier: MIT
 */

// Live events for the management app: physical key positions (reported from where they are
// first known, see zmk_studio_live_position), active layers, key codes sent to the host and
// battery levels. Nothing is sent until the app subscribes.

#include <zephyr/sys/atomic.h>
#include <zephyr/logging/log.h>
LOG_MODULE_DECLARE(zmk_studio, CONFIG_ZMK_STUDIO_LOG_LEVEL);

#include <zmk/keymap.h>
#include <zmk/studio/live.h>
#include <zmk/studio/rpc.h>
#include <zmk/events/keycode_state_changed.h>
#include <zmk/events/layer_state_changed.h>

#if IS_ENABLED(CONFIG_ZMK_BATTERY_REPORTING)
#include <zmk/events/battery_state_changed.h>
#endif

ZMK_RPC_SUBSYSTEM(live)

#define LIVE_RESPONSE(type, ...) ZMK_RPC_RESPONSE(live, type, __VA_ARGS__)

static atomic_t subscribed;

// The default layer is always on, but ZMK keeps it out of the layer state.
static uint32_t active_layers(void) {
    return zmk_keymap_layer_state() | BIT(zmk_keymap_layer_default());
}

zmk_studio_Response subscribe(const zmk_studio_Request *req) {
    bool on = req->subsystem.live.request_type.subscribe;
    atomic_set(&subscribed, on);
    LOG_DBG("Live events %s", on ? "on" : "off");

    zmk_live_State state = zmk_live_State_init_zero;
    state.active_layers = active_layers();
    return LIVE_RESPONSE(subscribe, state);
}

ZMK_RPC_SUBSYSTEM_HANDLER(live, subscribe, ZMK_STUDIO_RPC_HANDLER_UNSECURED);

void zmk_studio_live_position(uint32_t position, bool pressed) {
    if (!atomic_get(&subscribed)) {
        return;
    }

    zmk_studio_Notification n = ZMK_RPC_NOTIFICATION(
        live, position, (zmk_live_KeyPosition){.position = position, .pressed = pressed});
    zmk_rpc_queue_notification(&n);
}

static int live_event_mapper(const zmk_event_t *eh, zmk_studio_Notification *n) {
    if (!atomic_get(&subscribed)) {
        return -ENOTSUP;
    }

    if (as_zmk_layer_state_changed(eh)) {
        *n = ZMK_RPC_NOTIFICATION(live, active_layers, active_layers());
        return 0;
    }

    const struct zmk_keycode_state_changed *kc = as_zmk_keycode_state_changed(eh);
    if (kc) {
        *n = ZMK_RPC_NOTIFICATION(live, keycode,
                                  (zmk_live_Keycode){
                                      .usage_page = kc->usage_page,
                                      .keycode = kc->keycode,
                                      .pressed = kc->state,
                                      .implicit_modifiers = kc->implicit_modifiers,
                                  });
        return 0;
    }

#if IS_ENABLED(CONFIG_ZMK_BATTERY_REPORTING)
    const struct zmk_battery_state_changed *bat = as_zmk_battery_state_changed(eh);
    if (bat) {
        *n = ZMK_RPC_NOTIFICATION(live, battery,
                                  (zmk_live_Battery){.right = false,
                                                     .percent = bat->state_of_charge,
                                                     .millivolts = bat->millivolts});
        return 0;
    }

    const struct zmk_peripheral_battery_state_changed *pbat =
        as_zmk_peripheral_battery_state_changed(eh);
    if (pbat) {
        *n = ZMK_RPC_NOTIFICATION(live, battery,
                                  (zmk_live_Battery){.right = true,
                                                     .percent = pbat->state_of_charge,
                                                     .millivolts = pbat->millivolts});
        return 0;
    }
#endif

    return -ENOTSUP;
}

#if IS_ENABLED(CONFIG_ZMK_BATTERY_REPORTING)
ZMK_RPC_EVENT_MAPPER(live, live_event_mapper, zmk_layer_state_changed, zmk_keycode_state_changed,
                     zmk_battery_state_changed, zmk_peripheral_battery_state_changed);
#else
ZMK_RPC_EVENT_MAPPER(live, live_event_mapper, zmk_layer_state_changed, zmk_keycode_state_changed);
#endif
