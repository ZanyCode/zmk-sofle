/*
 * Copyright (c) 2026 The ZMK Contributors
 *
 * SPDX-License-Identifier: MIT
 */

// Device settings changeable at runtime (local addition, management app phase 5); see
// zmk/device_config.h. Applying only sets values the modules read when they need them (and
// restarts the battery timer), so it is safe from any thread; lighting state goes through the
// system work queue like the lighting keys.
//
// Central: changes are kept by an explicit save (with the keymap) as "dcfg/cfg", only while they
// differ from the firmware's values. Peripheral: applies what the central sends and saves it
// itself (debounced), so it starts with the same values when it is on its own.

#include <errno.h>
#include <string.h>
#include <zephyr/kernel.h>
#include <zephyr/settings/settings.h>
#include <zephyr/logging/log.h>

LOG_MODULE_DECLARE(zmk, CONFIG_ZMK_LOG_LEVEL);

#include <zmk/device_config.h>
#include <zmk/debounce.h>

#if IS_ENABLED(CONFIG_ZMK_BATTERY_REPORTING)
#include <zmk/battery.h>
#endif
#if IS_ENABLED(CONFIG_ZMK_RGB_UNDERGLOW)
#include <zmk/rgb_underglow.h>
#endif
#if IS_ENABLED(CONFIG_ZMK_BACKLIGHT)
#include <zmk/backlight.h>
#endif

#define IS_CENTRAL (!IS_ENABLED(CONFIG_ZMK_SPLIT) || IS_ENABLED(CONFIG_ZMK_SPLIT_ROLE_CENTRAL))
#define IS_BT_CENTRAL                                                                              \
    (IS_ENABLED(CONFIG_ZMK_SPLIT) && IS_ENABLED(CONFIG_ZMK_SPLIT_ROLE_CENTRAL) &&                  \
     IS_ENABLED(CONFIG_ZMK_SPLIT_BLE))

#if CONFIG_ZMK_KSCAN_DEBOUNCE_PRESS_MS >= 0
#define DEFAULT_DEBOUNCE_PRESS CONFIG_ZMK_KSCAN_DEBOUNCE_PRESS_MS
#else
#define DEFAULT_DEBOUNCE_PRESS 5 // the matrix driver's devicetree default
#endif
#if CONFIG_ZMK_KSCAN_DEBOUNCE_RELEASE_MS >= 0
#define DEFAULT_DEBOUNCE_RELEASE CONFIG_ZMK_KSCAN_DEBOUNCE_RELEASE_MS
#else
#define DEFAULT_DEBOUNCE_RELEASE 5
#endif

#define MAX_DEBOUNCE_MS 100

#define DEFAULTS                                                                                   \
    {                                                                                              \
        .idle_s = CONFIG_ZMK_IDLE_TIMEOUT / 1000,                                                  \
        .sleep_min = COND_CODE_1(IS_ENABLED(CONFIG_ZMK_SLEEP),                                     \
                                 (CONFIG_ZMK_IDLE_SLEEP_TIMEOUT / 60000), (0)),                    \
        .battery_interval_s = COND_CODE_1(IS_ENABLED(CONFIG_ZMK_BATTERY_REPORTING),                \
                                          (CONFIG_ZMK_BATTERY_REPORT_INTERVAL), (60)),             \
        .battery_bar_ms = COND_CODE_1(IS_ENABLED(CONFIG_ZMK_RGB_UNDERGLOW),                        \
                                      (CONFIG_ZMK_RGB_UNDERGLOW_BATTERY_BAR_MS), (0)),             \
        .debounce_press_ms = DEFAULT_DEBOUNCE_PRESS,                                               \
        .debounce_release_ms = DEFAULT_DEBOUNCE_RELEASE,                                           \
        .underglow_brt_min =                                                                       \
            COND_CODE_1(IS_ENABLED(CONFIG_ZMK_RGB_UNDERGLOW), (CONFIG_ZMK_RGB_UNDERGLOW_BRT_MIN), (0)), \
        .underglow_brt_max = COND_CODE_1(IS_ENABLED(CONFIG_ZMK_RGB_UNDERGLOW),                     \
                                         (CONFIG_ZMK_RGB_UNDERGLOW_BRT_MAX), (100)),               \
        .underglow_hue_step = COND_CODE_1(IS_ENABLED(CONFIG_ZMK_RGB_UNDERGLOW),                    \
                                          (CONFIG_ZMK_RGB_UNDERGLOW_HUE_STEP), (10)),              \
        .underglow_sat_step = COND_CODE_1(IS_ENABLED(CONFIG_ZMK_RGB_UNDERGLOW),                    \
                                          (CONFIG_ZMK_RGB_UNDERGLOW_SAT_STEP), (10)),              \
        .underglow_brt_step = COND_CODE_1(IS_ENABLED(CONFIG_ZMK_RGB_UNDERGLOW),                    \
                                          (CONFIG_ZMK_RGB_UNDERGLOW_BRT_STEP), (10)),              \
        .backlight_brt_step = COND_CODE_1(IS_ENABLED(CONFIG_ZMK_BACKLIGHT),                        \
                                          (CONFIG_ZMK_BACKLIGHT_BRT_STEP), (20)),                  \
        .flags = (IS_ENABLED(CONFIG_ZMK_RGB_UNDERGLOW_AUTO_OFF_IDLE)                               \
                      ? ZMK_DCFG_UNDERGLOW_OFF_IDLE                                                \
                      : 0) |                                                                       \
                 (IS_ENABLED(CONFIG_ZMK_RGB_UNDERGLOW_AUTO_OFF_USB) ? ZMK_DCFG_UNDERGLOW_OFF_USB   \
                                                                    : 0) |                         \
                 (IS_ENABLED(CONFIG_ZMK_BACKLIGHT_AUTO_OFF_IDLE) ? ZMK_DCFG_BACKLIGHT_OFF_IDLE     \
                                                                 : 0) |                            \
                 (IS_ENABLED(CONFIG_ZMK_BACKLIGHT_AUTO_OFF_USB) ? ZMK_DCFG_BACKLIGHT_OFF_USB : 0), \
    }

static const struct zmk_device_config defaults = DEFAULTS;
static struct zmk_device_config live = DEFAULTS;
// What flash holds (the defaults when nothing is saved).
static struct zmk_device_config saved = DEFAULTS;

static struct k_spinlock lock;

const struct zmk_device_config *zmk_device_config(void) { return &live; }

void zmk_device_config_defaults(struct zmk_device_config *out) { *out = defaults; }

int zmk_device_config_validate(const struct zmk_device_config *c) {
    if (c->idle_s != 0 && c->idle_s < 5) {
        return -EINVAL;
    }
    if (c->sleep_min > 24 * 60) {
        return -EINVAL;
    }
    if (c->sleep_min && !IS_ENABLED(CONFIG_ZMK_SLEEP)) {
        return -ENOTSUP;
    }
    if (c->battery_interval_s < 5 || c->battery_interval_s > 3600) {
        return -EINVAL;
    }
    if (c->battery_bar_ms > 30000) {
        return -EINVAL;
    }
    if (c->debounce_press_ms > MAX_DEBOUNCE_MS || c->debounce_release_ms > MAX_DEBOUNCE_MS) {
        return -EINVAL;
    }
    if (c->underglow_brt_max > 100 || c->underglow_brt_min > c->underglow_brt_max) {
        return -EINVAL;
    }
    if (c->underglow_hue_step < 1 || c->underglow_hue_step > 180 || c->underglow_sat_step < 1 ||
        c->underglow_sat_step > 100 || c->underglow_brt_step < 1 || c->underglow_brt_step > 100 ||
        c->backlight_brt_step < 1 || c->backlight_brt_step > 100) {
        return -EINVAL;
    }
    if (c->flags & ~(ZMK_DCFG_UNDERGLOW_OFF_IDLE | ZMK_DCFG_UNDERGLOW_OFF_USB |
                     ZMK_DCFG_BACKLIGHT_OFF_IDLE | ZMK_DCFG_BACKLIGHT_OFF_USB)) {
        return -EINVAL;
    }
    return 0;
}

static void apply(void) {
    zmk_debounce_override_press_ms = live.debounce_press_ms;
    zmk_debounce_override_release_ms = live.debounce_release_ms;
#if IS_ENABLED(CONFIG_ZMK_BATTERY_REPORTING)
    static uint16_t battery_interval = COND_CODE_1(IS_ENABLED(CONFIG_ZMK_BATTERY_REPORTING),
                                                   (CONFIG_ZMK_BATTERY_REPORT_INTERVAL), (0));
    if (battery_interval != live.battery_interval_s) {
        battery_interval = live.battery_interval_s;
        zmk_battery_interval_changed();
    }
#endif
    // Idle and sleep times, lighting limits, steps and auto-off are read where they are used.
}

static void set_live(const struct zmk_device_config *cfg) {
    K_SPINLOCK(&lock) { live = *cfg; }
    apply();
}

static int save_record(const struct zmk_device_config *cfg) {
    int ret;
    if (memcmp(cfg, &defaults, sizeof(*cfg)) == 0) {
        ret = settings_delete("dcfg/cfg");
    } else {
        ret = settings_save_one("dcfg/cfg", cfg, sizeof(*cfg));
    }
    if (ret == 0) {
        saved = *cfg;
    }
    return ret;
}

static int dcfg_handle_set(const char *name, size_t len, settings_read_cb read_cb, void *cb_arg) {
    if (strcmp(name, "cfg") != 0) {
        return -ENOENT;
    }
    struct zmk_device_config cfg;
    if (len != sizeof(cfg)) {
        LOG_WRN("Ignoring saved device settings of another size (%d)", len);
        return 0;
    }
    int ret = read_cb(cb_arg, &cfg, sizeof(cfg));
    if (ret < 0) {
        return ret;
    }
    if (zmk_device_config_validate(&cfg) < 0) {
        LOG_WRN("Ignoring invalid saved device settings");
        return 0;
    }
    saved = cfg;
    return 0;
}

// Runs inside settings_load(): only sets values, no settings I/O and no waiting for work.
static int dcfg_handle_commit(void) {
    set_live(&saved);
    return 0;
}

SETTINGS_STATIC_HANDLER_DEFINE(dcfg, "dcfg", NULL, dcfg_handle_set, dcfg_handle_commit, NULL);

#if IS_CENTRAL

#if IS_BT_CENTRAL
// Lighting state for the peripheral and whether the config has to go there; sent by sync_work.
static struct zmk_underglow_settings pending_underglow;
static struct zmk_backlight_settings pending_backlight;
static bool underglow_pending, backlight_pending;
static uint32_t generation;                    // bumped by every change of the live config
static uint32_t sent_generation = UINT32_MAX;  // the generation last written to the peripheral
static struct zmk_device_config peripheral;    // as last read
static bool peripheral_known;
#endif

static struct zmk_underglow_settings local_underglow;
static struct zmk_backlight_settings local_backlight;
static bool local_underglow_pending, local_backlight_pending;

static void sync_work_handler(struct k_work *work) {
    struct zmk_underglow_settings ug;
    struct zmk_backlight_settings bl;
    bool do_ug, do_bl;

    K_SPINLOCK(&lock) {
        ug = local_underglow;
        bl = local_backlight;
        do_ug = local_underglow_pending;
        do_bl = local_backlight_pending;
        local_underglow_pending = local_backlight_pending = false;
    }
#if IS_ENABLED(CONFIG_ZMK_RGB_UNDERGLOW)
    if (do_ug) {
        zmk_rgb_underglow_apply_settings(&ug);
    }
#endif
#if IS_ENABLED(CONFIG_ZMK_BACKLIGHT)
    if (do_bl) {
        zmk_backlight_apply_settings(&bl);
    }
#endif

#if IS_BT_CENTRAL
    uint8_t msg[ZMK_DEVICE_CONFIG_MSG_MAX_LEN];
    K_SPINLOCK(&lock) {
        ug = pending_underglow;
        bl = pending_backlight;
        do_ug = underglow_pending;
        do_bl = backlight_pending;
        underglow_pending = backlight_pending = false;
    }
    if (do_ug) {
        msg[0] = ZMK_DEVICE_CONFIG_MSG_UNDERGLOW;
        memcpy(&msg[1], &ug, sizeof(ug));
        zmk_split_bt_central_write_device_config(msg, 1 + sizeof(ug));
    }
    if (do_bl) {
        msg[0] = ZMK_DEVICE_CONFIG_MSG_BACKLIGHT;
        memcpy(&msg[1], &bl, sizeof(bl));
        zmk_split_bt_central_write_device_config(msg, 1 + sizeof(bl));
    }

    // The config: written once per change while the peripheral's differs (a peripheral that
    // refuses it is not asked again until the next change).
    struct zmk_device_config cfg;
    bool send = false;
    uint32_t gen = 0;
    K_SPINLOCK(&lock) {
        cfg = live;
        gen = generation;
        send = peripheral_known && memcmp(&peripheral, &cfg, sizeof(cfg)) != 0 &&
               sent_generation != gen;
        if (send) {
            sent_generation = gen;
        }
    }
    if (send) {
        msg[0] = ZMK_DEVICE_CONFIG_MSG_CONFIG;
        memcpy(&msg[1], &cfg, sizeof(cfg));
        int ret = zmk_split_bt_central_write_device_config(msg, 1 + sizeof(cfg));
        LOG_DBG("Device settings sent to the peripheral (%d)", ret);
        if (ret < 0) {
            // Not sent (a write still in flight: its answer runs this again): try again.
            K_SPINLOCK(&lock) {
                if (sent_generation == gen) {
                    sent_generation = UINT32_MAX;
                }
            }
        }
    }
#endif
}

static K_WORK_DEFINE(sync_work, sync_work_handler);

#if IS_BT_CENTRAL
void zmk_device_config_on_peripheral_read(const uint8_t *buf, size_t len, bool first) {
    K_SPINLOCK(&lock) {
        peripheral_known =
            len == 1 + sizeof(peripheral) && buf[0] == ZMK_DEVICE_CONFIG_MSG_CONFIG;
        if (peripheral_known) {
            memcpy(&peripheral, &buf[1], sizeof(peripheral));
        }
        if (first) {
            sent_generation = UINT32_MAX;
        }
    }
    k_work_submit(&sync_work);
}

void zmk_device_config_on_peripheral_lost(void) {
    K_SPINLOCK(&lock) { peripheral_known = false; }
}

int zmk_device_config_peripheral(struct zmk_device_config *out) {
    int ret = -ENODATA;
    K_SPINLOCK(&lock) {
        if (peripheral_known) {
            *out = peripheral;
            ret = 0;
        }
    }
    return ret;
}
#else
int zmk_device_config_peripheral(struct zmk_device_config *out) { return -ENODATA; }
#endif

static void changed(void) {
#if IS_BT_CENTRAL
    K_SPINLOCK(&lock) { generation++; }
#endif
    k_work_submit(&sync_work);
}

int zmk_device_config_set(const struct zmk_device_config *cfg) {
    int ret = zmk_device_config_validate(cfg);
    if (ret < 0) {
        return ret;
    }
    set_live(cfg);
    changed();
    return 0;
}

bool zmk_device_config_unsaved(void) { return memcmp(&live, &saved, sizeof(live)) != 0; }

int zmk_device_config_save(void) {
    if (!zmk_device_config_unsaved()) {
        return 0;
    }
    return save_record(&live);
}

int zmk_device_config_discard(void) {
    if (!zmk_device_config_unsaved()) {
        return 0;
    }
    set_live(&saved);
    changed();
    return 0;
}

int zmk_device_config_reset_settings(void) {
    int ret = settings_delete("dcfg/cfg");
    saved = defaults;
    set_live(&defaults);
    changed();
    return ret;
}

int zmk_device_config_set_underglow(const struct zmk_underglow_settings *s) {
#if IS_ENABLED(CONFIG_ZMK_RGB_UNDERGLOW)
    if (s->hue >= 360 || s->saturation > 100 || s->brightness > 100 || s->speed < 1 ||
        s->speed > 5 || s->effect >= ZMK_RGB_UNDERGLOW_EFFECT_COUNT || s->on > 1) {
        return -EINVAL;
    }
    K_SPINLOCK(&lock) {
        local_underglow = *s;
        local_underglow_pending = true;
#if IS_BT_CENTRAL
        pending_underglow = *s;
        underglow_pending = true;
#endif
    }
    k_work_submit(&sync_work);
    return 0;
#else
    return -ENOTSUP;
#endif
}

int zmk_device_config_set_backlight(const struct zmk_backlight_settings *s) {
#if IS_ENABLED(CONFIG_ZMK_BACKLIGHT)
    if (s->brightness > 100 || s->on > 1) {
        return -EINVAL;
    }
    K_SPINLOCK(&lock) {
        local_backlight = *s;
        local_backlight_pending = true;
#if IS_BT_CENTRAL
        pending_backlight = *s;
        backlight_pending = true;
#endif
    }
    k_work_submit(&sync_work);
    return 0;
#else
    return -ENOTSUP;
#endif
}

#else // peripheral

static void save_work_handler(struct k_work *work) {
    struct zmk_device_config cfg;
    K_SPINLOCK(&lock) { cfg = live; }
    if (memcmp(&cfg, &saved, sizeof(cfg)) != 0) {
        int ret = save_record(&cfg);
        LOG_DBG("Device settings saved (%d)", ret);
    }
}

static K_WORK_DELAYABLE_DEFINE(save_work, save_work_handler);

static struct zmk_underglow_settings received_underglow;
static struct zmk_backlight_settings received_backlight;
static bool underglow_received, backlight_received;

static void lighting_work_handler(struct k_work *work) {
    struct zmk_underglow_settings ug;
    struct zmk_backlight_settings bl;
    bool do_ug, do_bl;
    K_SPINLOCK(&lock) {
        ug = received_underglow;
        bl = received_backlight;
        do_ug = underglow_received;
        do_bl = backlight_received;
        underglow_received = backlight_received = false;
    }
#if IS_ENABLED(CONFIG_ZMK_RGB_UNDERGLOW)
    if (do_ug) {
        zmk_rgb_underglow_apply_settings(&ug);
    }
#endif
#if IS_ENABLED(CONFIG_ZMK_BACKLIGHT)
    if (do_bl) {
        zmk_backlight_apply_settings(&bl);
    }
#endif
}

static K_WORK_DEFINE(lighting_work, lighting_work_handler);

// Called from the Bluetooth receive thread: applying only sets values; saving and lighting are
// handed to the system work queue.
int zmk_device_config_receive(const uint8_t *buf, size_t len) {
    if (len < 1) {
        return -EINVAL;
    }
    switch (buf[0]) {
    case ZMK_DEVICE_CONFIG_MSG_CONFIG: {
        struct zmk_device_config cfg;
        if (len != 1 + sizeof(cfg)) {
            return -EINVAL;
        }
        memcpy(&cfg, &buf[1], sizeof(cfg));
        int ret = zmk_device_config_validate(&cfg);
        if (ret < 0) {
            return ret;
        }
        set_live(&cfg);
        k_work_reschedule(&save_work, K_MSEC(CONFIG_ZMK_SETTINGS_SAVE_DEBOUNCE));
        return 0;
    }
    case ZMK_DEVICE_CONFIG_MSG_UNDERGLOW:
        if (len != 1 + sizeof(received_underglow)) {
            return -EINVAL;
        }
        K_SPINLOCK(&lock) {
            memcpy(&received_underglow, &buf[1], sizeof(received_underglow));
            underglow_received = true;
        }
        k_work_submit(&lighting_work);
        return 0;
    case ZMK_DEVICE_CONFIG_MSG_BACKLIGHT:
        if (len != 1 + sizeof(received_backlight)) {
            return -EINVAL;
        }
        K_SPINLOCK(&lock) {
            memcpy(&received_backlight, &buf[1], sizeof(received_backlight));
            backlight_received = true;
        }
        k_work_submit(&lighting_work);
        return 0;
    default:
        return -ENOTSUP;
    }
}

size_t zmk_device_config_encode(uint8_t *buf, size_t len) {
    if (len < 1 + sizeof(live)) {
        return 0;
    }
    buf[0] = ZMK_DEVICE_CONFIG_MSG_CONFIG;
    K_SPINLOCK(&lock) { memcpy(&buf[1], &live, sizeof(live)); }
    return 1 + sizeof(live);
}

int zmk_device_config_peripheral(struct zmk_device_config *out) { return -ENODATA; }

#endif // IS_CENTRAL
