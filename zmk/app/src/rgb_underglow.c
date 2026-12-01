/*
 * Copyright (c) 2020 The ZMK Contributors
 *
 * SPDX-License-Identifier: MIT
 */

#include <zephyr/device.h>
#include <zephyr/init.h>
#include <zephyr/kernel.h>
#include <zephyr/settings/settings.h>

#include <math.h>
#include <stdlib.h>

#include <zephyr/logging/log.h>

#include <zephyr/drivers/led_strip.h>
#include <drivers/ext_power.h>

#include <zmk/rgb_underglow.h>
#include <zmk/battery.h>

#include <zmk/activity.h>
#include <zmk/usb.h>
#include <zmk/event_manager.h>
#include <zmk/events/activity_state_changed.h>
#include <zmk/events/usb_conn_state_changed.h>
#include <zmk/workqueue.h>
#include <zmk/device_config.h>

LOG_MODULE_DECLARE(zmk, CONFIG_ZMK_LOG_LEVEL);

#if !DT_HAS_CHOSEN(zmk_underglow)

#error "A zmk,underglow chosen node must be declared"

#endif

#define STRIP_CHOSEN DT_CHOSEN(zmk_underglow)
#define STRIP_NUM_PIXELS DT_PROP(STRIP_CHOSEN, chain_length)

#define HUE_MAX 360
#define SAT_MAX 100
#define BRT_MAX 100

BUILD_ASSERT(CONFIG_ZMK_RGB_UNDERGLOW_BRT_MIN <= CONFIG_ZMK_RGB_UNDERGLOW_BRT_MAX,
             "ERROR: RGB underglow maximum brightness is less than minimum brightness");

// The brightness range, steps, battery bar and auto-off come from the device settings
// (zmk/device_config.h, changeable at runtime); the Kconfig values are their defaults.
#define DCFG zmk_device_config()

enum rgb_underglow_effect {
    UNDERGLOW_EFFECT_SOLID,
    UNDERGLOW_EFFECT_BREATHE,
    UNDERGLOW_EFFECT_SPECTRUM,
    UNDERGLOW_EFFECT_SWIRL,
    UNDERGLOW_EFFECT_NUMBER // Used to track number of underglow effects
};

BUILD_ASSERT(UNDERGLOW_EFFECT_NUMBER == ZMK_RGB_UNDERGLOW_EFFECT_COUNT);

struct rgb_underglow_state {
    struct zmk_led_hsb color;
    uint8_t animation_speed;
    uint8_t current_effect;
    uint16_t animation_step;
    bool on;
};

static const struct device *led_strip;

static struct led_rgb pixels[STRIP_NUM_PIXELS];

static struct rgb_underglow_state state;

#if IS_ENABLED(CONFIG_ZMK_RGB_UNDERGLOW_EXT_POWER)
static const struct device *const ext_power = DEVICE_DT_GET(DT_INST(0, zmk_ext_power_generic));
#endif

static struct zmk_led_hsb hsb_scale_min_max(struct zmk_led_hsb hsb) {
    const int min = DCFG->underglow_brt_min, max = DCFG->underglow_brt_max;
    hsb.b = min + (MAX(max, min) - min) * hsb.b / BRT_MAX;
    return hsb;
}

static struct zmk_led_hsb hsb_scale_zero_max(struct zmk_led_hsb hsb) {
    hsb.b = hsb.b * DCFG->underglow_brt_max / BRT_MAX;
    return hsb;
}

static struct led_rgb hsb_to_rgb(struct zmk_led_hsb hsb) {
    float r = 0, g = 0, b = 0;

    uint8_t i = hsb.h / 60;
    float v = hsb.b / ((float)BRT_MAX);
    float s = hsb.s / ((float)SAT_MAX);
    float f = hsb.h / ((float)HUE_MAX) * 6 - i;
    float p = v * (1 - s);
    float q = v * (1 - f * s);
    float t = v * (1 - (1 - f) * s);

    switch (i % 6) {
    case 0:
        r = v;
        g = t;
        b = p;
        break;
    case 1:
        r = q;
        g = v;
        b = p;
        break;
    case 2:
        r = p;
        g = v;
        b = t;
        break;
    case 3:
        r = p;
        g = q;
        b = v;
        break;
    case 4:
        r = t;
        g = p;
        b = v;
        break;
    case 5:
        r = v;
        g = p;
        b = q;
        break;
    }

    struct led_rgb rgb = {r : r * 255, g : g * 255, b : b * 255};

    return rgb;
}

static struct led_rgb battery_to_color(uint8_t battery_level) {
    struct zmk_led_hsb hsb;

    // Map battery percentage to hue (0-120 degrees)
    // 0% = Red (0°), 50% = Yellow (60°), 100% = Green (120°)
    if (battery_level >= 100) {
        hsb.h = 120; // Green
    } else {
        hsb.h = (battery_level * 120) / 100;
    }

    hsb.s = 100; // Full saturation
    hsb.b = 50;  // Medium brightness

    return hsb_to_rgb(hsb_scale_zero_max(hsb));
}

static void zmk_rgb_underglow_effect_solid(void) {
    for (int i = 0; i < STRIP_NUM_PIXELS; i++) {
        pixels[i] = hsb_to_rgb(hsb_scale_min_max(state.color));
    }
}

static void zmk_rgb_underglow_effect_breathe(void) {
    for (int i = 0; i < STRIP_NUM_PIXELS; i++) {
        struct zmk_led_hsb hsb = state.color;
        hsb.b = abs(state.animation_step - 1200) / 12;

        pixels[i] = hsb_to_rgb(hsb_scale_zero_max(hsb));
    }

    state.animation_step += state.animation_speed * 10;

    if (state.animation_step > 2400) {
        state.animation_step = 0;
    }
}

static void zmk_rgb_underglow_effect_spectrum(void) {
    for (int i = 0; i < STRIP_NUM_PIXELS; i++) {
        struct zmk_led_hsb hsb = state.color;
        hsb.h = state.animation_step;

        pixels[i] = hsb_to_rgb(hsb_scale_min_max(hsb));
    }

    state.animation_step += state.animation_speed;
    state.animation_step = state.animation_step % HUE_MAX;
}

static void zmk_rgb_underglow_effect_swirl(void) {
    for (int i = 0; i < STRIP_NUM_PIXELS; i++) {
        struct zmk_led_hsb hsb = state.color;
        hsb.h = (HUE_MAX / STRIP_NUM_PIXELS * i + state.animation_step) % HUE_MAX;

        pixels[i] = hsb_to_rgb(hsb_scale_min_max(hsb));
    }

    state.animation_step += state.animation_speed * 2;
    state.animation_step = state.animation_step % HUE_MAX;
}

static void set_ext_power(bool enable) {
#if IS_ENABLED(CONFIG_ZMK_RGB_UNDERGLOW_EXT_POWER)
    if (ext_power != NULL) {
        int rc = enable ? ext_power_enable(ext_power) : ext_power_disable(ext_power);
        if (rc != 0) {
            LOG_ERR("Unable to %s EXT_POWER: %d", enable ? "enable" : "disable", rc);
        }
    }
#endif
}

/*
 * Battery bar: for a few seconds after start-up, and whenever the keyboard becomes active
 * again after being idle (CONFIG_ZMK_IDLE_TIMEOUT), each half shows its own charge as a bar
 * over its six key columns, red (empty) to green (full). It is drawn over whatever the underglow is
 * doing; afterwards the underglow effect continues, or the strip goes dark again.
 */
// Redrawn regularly: the first frame after switching EXT_POWER on can be lost while the
// LEDs power up, and the charge reading may only arrive shortly after start-up.
#define BATTERY_BAR_REFRESH_MS 100

// Strip positions in the order the bar fills. On both halves LED 0 lights the thumb keys and
// LEDs 1..6 each light a whole key column, from the inner column out to the pinky column; the
// bar fills the columns from the pinky inwards.
static const uint8_t battery_bar_leds[] = {6, 5, 4, 3, 2, 1};

BUILD_ASSERT(ARRAY_SIZE(battery_bar_leds) <= STRIP_NUM_PIXELS,
             "Battery bar uses more LEDs than the strip has");

static bool battery_bar_active;
static bool battery_bar_powered;
static int64_t battery_bar_end_ms;

static void battery_bar_draw(void) {
    const int bar_len = ARRAY_SIZE(battery_bar_leds);
    uint8_t level = zmk_battery_state_of_charge();

    // 0 means no reading yet (right after start-up), so nothing is lit until one arrives.
    int lit = level == 0 ? 0 : MAX(1, (level * bar_len + 50) / 100);
    lit = MIN(lit, bar_len);

    for (int i = 0; i < STRIP_NUM_PIXELS; i++) {
        pixels[i] = (struct led_rgb){r : 0, g : 0, b : 0};
    }
    struct led_rgb color = battery_to_color(level);
    for (int i = 0; i < lit; i++) {
        pixels[battery_bar_leds[i]] = color;
    }

    int err = led_strip_update_rgb(led_strip, pixels, STRIP_NUM_PIXELS);
    if (err < 0) {
        LOG_ERR("Failed to update the RGB strip (%d)", err);
    }
}

static void battery_bar_work_handler(struct k_work *work);
static K_WORK_DELAYABLE_DEFINE(battery_bar_work, battery_bar_work_handler);

// Runs on the low-priority work queue, like the effect tick and the "off" blanking, so the
// three never draw at the same time.
static void battery_bar_work_handler(struct k_work *work) {
    if (k_uptime_get() < battery_bar_end_ms) {
        if (!battery_bar_powered) {
            set_ext_power(true);
            battery_bar_powered = true;
        }
        battery_bar_draw();
        k_work_schedule_for_queue(zmk_workqueue_lowprio_work_q(), &battery_bar_work,
                                  K_MSEC(BATTERY_BAR_REFRESH_MS));
        return;
    }

    battery_bar_active = false;
    battery_bar_powered = false;
    if (state.on) {
        return; // the effect tick draws the underglow again
    }

    for (int i = 0; i < STRIP_NUM_PIXELS; i++) {
        pixels[i] = (struct led_rgb){r : 0, g : 0, b : 0};
    }
    led_strip_update_rgb(led_strip, pixels, STRIP_NUM_PIXELS);
    set_ext_power(false);
}

int zmk_rgb_underglow_show_battery(void) {
    if (!led_strip)
        return -ENODEV;

    if (DCFG->battery_bar_ms == 0) {
        return 0;
    }

    battery_bar_end_ms = k_uptime_get() + DCFG->battery_bar_ms;
    battery_bar_active = true;
    k_work_reschedule_for_queue(zmk_workqueue_lowprio_work_q(), &battery_bar_work, K_NO_WAIT);

    return 0;
}

static void zmk_rgb_underglow_tick(struct k_work *work) {
    if (battery_bar_active) {
        return;
    }

    switch (state.current_effect) {
    case UNDERGLOW_EFFECT_SOLID:
        zmk_rgb_underglow_effect_solid();
        break;
    case UNDERGLOW_EFFECT_BREATHE:
        zmk_rgb_underglow_effect_breathe();
        break;
    case UNDERGLOW_EFFECT_SPECTRUM:
        zmk_rgb_underglow_effect_spectrum();
        break;
    case UNDERGLOW_EFFECT_SWIRL:
        zmk_rgb_underglow_effect_swirl();
        break;
    }

    int err = led_strip_update_rgb(led_strip, pixels, STRIP_NUM_PIXELS);
    if (err < 0) {
        LOG_ERR("Failed to update the RGB strip (%d)", err);
    }
}

K_WORK_DEFINE(underglow_tick_work, zmk_rgb_underglow_tick);

static void zmk_rgb_underglow_tick_handler(struct k_timer *timer) {
    if (!state.on) {
        return;
    }

    k_work_submit_to_queue(zmk_workqueue_lowprio_work_q(), &underglow_tick_work);
}

K_TIMER_DEFINE(underglow_tick, zmk_rgb_underglow_tick_handler, NULL);

#if IS_ENABLED(CONFIG_SETTINGS)
static int rgb_settings_set(const char *name, size_t len, settings_read_cb read_cb, void *cb_arg) {
    const char *next;
    int rc;

    if (settings_name_steq(name, "state", &next) && !next) {
        if (len != sizeof(state)) {
            return -EINVAL;
        }

        rc = read_cb(cb_arg, &state, sizeof(state));
        if (rc >= 0) {
            // A saved effect that no longer exists (the old battery effects 4 and 5).
            if (state.current_effect >= UNDERGLOW_EFFECT_NUMBER) {
                state.current_effect = CONFIG_ZMK_RGB_UNDERGLOW_EFF_START;
            }

            if (state.on) {
                k_timer_start(&underglow_tick, K_NO_WAIT, K_MSEC(50));
            }

            return 0;
        }

        return rc;
    }

    return -ENOENT;
}

// Runs once all saved settings are loaded at start-up, so EXT_POWER restoring its saved
// state cannot switch the LEDs off under the start-up battery bar.
static int rgb_settings_commit(void) { return zmk_rgb_underglow_show_battery(); }

SETTINGS_STATIC_HANDLER_DEFINE(rgb_underglow, "rgb/underglow", NULL, rgb_settings_set,
                               rgb_settings_commit, NULL);

static void zmk_rgb_underglow_save_state_work(struct k_work *_work) {
    settings_save_one("rgb/underglow/state", &state, sizeof(state));
}

static struct k_work_delayable underglow_save_work;
#endif

static int zmk_rgb_underglow_init(void) {
    led_strip = DEVICE_DT_GET(STRIP_CHOSEN);

#if IS_ENABLED(CONFIG_ZMK_RGB_UNDERGLOW_EXT_POWER)
    if (!device_is_ready(ext_power)) {
        LOG_ERR("External power device \"%s\" is not ready", ext_power->name);
        return -ENODEV;
    }
#endif

    state = (struct rgb_underglow_state){
        color : {
            h : CONFIG_ZMK_RGB_UNDERGLOW_HUE_START,
            s : CONFIG_ZMK_RGB_UNDERGLOW_SAT_START,
            b : CONFIG_ZMK_RGB_UNDERGLOW_BRT_START,
        },
        animation_speed : CONFIG_ZMK_RGB_UNDERGLOW_SPD_START,
        current_effect : CONFIG_ZMK_RGB_UNDERGLOW_EFF_START,
        animation_step : 0,
        on : IS_ENABLED(CONFIG_ZMK_RGB_UNDERGLOW_ON_START)
    };

#if IS_ENABLED(CONFIG_SETTINGS)
    k_work_init_delayable(&underglow_save_work, zmk_rgb_underglow_save_state_work);
#endif

#if IS_ENABLED(CONFIG_ZMK_RGB_UNDERGLOW_AUTO_OFF_USB)
    state.on = zmk_usb_is_powered();
#endif

    if (state.on) {
        k_timer_start(&underglow_tick, K_NO_WAIT, K_MSEC(50));
    }

#if !IS_ENABLED(CONFIG_SETTINGS)
    zmk_rgb_underglow_show_battery();
#endif

    return 0;
}

int zmk_rgb_underglow_save_state(void) {
#if IS_ENABLED(CONFIG_SETTINGS)
    int ret = k_work_reschedule(&underglow_save_work, K_MSEC(CONFIG_ZMK_SETTINGS_SAVE_DEBOUNCE));
    return MIN(ret, 0);
#else
    return 0;
#endif
}

int zmk_rgb_underglow_get_state(bool *on_off) {
    if (!led_strip)
        return -ENODEV;

    *on_off = state.on;
    return 0;
}

int zmk_rgb_underglow_on(void) {
    if (!led_strip)
        return -ENODEV;

#if IS_ENABLED(CONFIG_ZMK_RGB_UNDERGLOW_EXT_POWER)
    if (ext_power != NULL) {
        int rc = ext_power_enable(ext_power);
        if (rc != 0) {
            LOG_ERR("Unable to enable EXT_POWER: %d", rc);
        }
    }
#endif

    state.on = true;
    state.animation_step = 0;
    k_timer_start(&underglow_tick, K_NO_WAIT, K_MSEC(50));

    return zmk_rgb_underglow_save_state();
}

static void zmk_rgb_underglow_off_handler(struct k_work *work) {
    if (battery_bar_active) {
        return; // the battery bar blanks the strip when it ends
    }

    for (int i = 0; i < STRIP_NUM_PIXELS; i++) {
        pixels[i] = (struct led_rgb){r : 0, g : 0, b : 0};
    }

    led_strip_update_rgb(led_strip, pixels, STRIP_NUM_PIXELS);
}

K_WORK_DEFINE(underglow_off_work, zmk_rgb_underglow_off_handler);

int zmk_rgb_underglow_off(void) {
    if (!led_strip)
        return -ENODEV;

    // While the battery bar is showing it keeps EXT_POWER on and switches it off when it ends.
    if (!battery_bar_active) {
        set_ext_power(false);
    }

    k_work_submit_to_queue(zmk_workqueue_lowprio_work_q(), &underglow_off_work);

    k_timer_stop(&underglow_tick);
    state.on = false;

    return zmk_rgb_underglow_save_state();
}

int zmk_rgb_underglow_calc_effect(int direction) {
    return (state.current_effect + UNDERGLOW_EFFECT_NUMBER + direction) % UNDERGLOW_EFFECT_NUMBER;
}

int zmk_rgb_underglow_select_effect(int effect) {
    if (!led_strip)
        return -ENODEV;

    if (effect < 0 || effect >= UNDERGLOW_EFFECT_NUMBER) {
        return -EINVAL;
    }

    state.current_effect = effect;
    state.animation_step = 0;

    return zmk_rgb_underglow_save_state();
}

int zmk_rgb_underglow_cycle_effect(int direction) {
    return zmk_rgb_underglow_select_effect(zmk_rgb_underglow_calc_effect(direction));
}

int zmk_rgb_underglow_toggle(void) {
    return state.on ? zmk_rgb_underglow_off() : zmk_rgb_underglow_on();
}

int zmk_rgb_underglow_set_hsb(struct zmk_led_hsb color) {
    if (color.h > HUE_MAX || color.s > SAT_MAX || color.b > BRT_MAX) {
        return -ENOTSUP;
    }

    state.color = color;

    return 0;
}

struct zmk_led_hsb zmk_rgb_underglow_calc_hue(int direction) {
    struct zmk_led_hsb color = state.color;

    color.h += HUE_MAX + (direction * DCFG->underglow_hue_step);
    color.h %= HUE_MAX;

    return color;
}

struct zmk_led_hsb zmk_rgb_underglow_calc_sat(int direction) {
    struct zmk_led_hsb color = state.color;

    int s = color.s + (direction * DCFG->underglow_sat_step);
    if (s < 0) {
        s = 0;
    } else if (s > SAT_MAX) {
        s = SAT_MAX;
    }
    color.s = s;

    return color;
}

struct zmk_led_hsb zmk_rgb_underglow_calc_brt(int direction) {
    struct zmk_led_hsb color = state.color;

    int b = color.b + (direction * DCFG->underglow_brt_step);
    color.b = CLAMP(b, 0, BRT_MAX);

    return color;
}

int zmk_rgb_underglow_change_hue(int direction) {
    if (!led_strip)
        return -ENODEV;

    state.color = zmk_rgb_underglow_calc_hue(direction);

    return zmk_rgb_underglow_save_state();
}

int zmk_rgb_underglow_change_sat(int direction) {
    if (!led_strip)
        return -ENODEV;

    state.color = zmk_rgb_underglow_calc_sat(direction);

    return zmk_rgb_underglow_save_state();
}

int zmk_rgb_underglow_change_brt(int direction) {
    if (!led_strip)
        return -ENODEV;

    state.color = zmk_rgb_underglow_calc_brt(direction);

    return zmk_rgb_underglow_save_state();
}

int zmk_rgb_underglow_change_spd(int direction) {
    if (!led_strip)
        return -ENODEV;

    if (state.animation_speed == 1 && direction < 0) {
        return 0;
    }

    state.animation_speed += direction;

    if (state.animation_speed > 5) {
        state.animation_speed = 5;
    }

    return zmk_rgb_underglow_save_state();
}

struct rgb_underglow_sleep_state {
    bool is_awake;
    bool rgb_state_before_sleeping;
};

static int rgb_underglow_auto_state(bool target_wake_state) {
    static struct rgb_underglow_sleep_state sleep_state = {
        is_awake : true,
        rgb_state_before_sleeping : false
    };

    // wake up event while awake, or sleep event while sleeping -> no-op
    if (target_wake_state == sleep_state.is_awake) {
        return 0;
    }
    sleep_state.is_awake = target_wake_state;

    if (sleep_state.is_awake) {
        if (sleep_state.rgb_state_before_sleeping) {
            return zmk_rgb_underglow_on();
        } else {
            return zmk_rgb_underglow_off();
        }
    } else {
        sleep_state.rgb_state_before_sleeping = state.on;
        return zmk_rgb_underglow_off();
    }
}

// Switching off follows the device settings (off while idle, off without USB power); switching
// back on always happens, so lights an auto-off took away come back after the setting changes.
static int rgb_underglow_event_listener(const zmk_event_t *eh) {
    if (as_zmk_activity_state_changed(eh)) {
        bool awake = zmk_activity_get_state() == ZMK_ACTIVITY_ACTIVE;
        if (!awake && !(DCFG->flags & ZMK_DCFG_UNDERGLOW_OFF_IDLE)) {
            return 0;
        }
        return rgb_underglow_auto_state(awake);
    }

#if IS_ENABLED(CONFIG_USB_DEVICE_STACK)
    if (as_zmk_usb_conn_state_changed(eh)) {
        bool powered = zmk_usb_is_powered();
        if (!powered && !(DCFG->flags & ZMK_DCFG_UNDERGLOW_OFF_USB)) {
            return 0;
        }
        return rgb_underglow_auto_state(powered);
    }
#endif

    return -ENOTSUP;
}

ZMK_LISTENER(rgb_underglow, rgb_underglow_event_listener);
ZMK_SUBSCRIPTION(rgb_underglow, zmk_activity_state_changed);

#if IS_ENABLED(CONFIG_USB_DEVICE_STACK)
ZMK_SUBSCRIPTION(rgb_underglow, zmk_usb_conn_state_changed);
#endif

int zmk_rgb_underglow_get_settings(struct zmk_underglow_settings *out) {
    if (!led_strip)
        return -ENODEV;

    *out = (struct zmk_underglow_settings){
        .hue = state.color.h,
        .saturation = state.color.s,
        .brightness = state.color.b,
        .speed = state.animation_speed,
        .effect = state.current_effect,
        .on = state.on,
    };
    return 0;
}

int zmk_rgb_underglow_apply_settings(const struct zmk_underglow_settings *s) {
    if (!led_strip)
        return -ENODEV;

    if (s->hue >= HUE_MAX || s->saturation > SAT_MAX || s->brightness > BRT_MAX || s->speed < 1 ||
        s->speed > 5 || s->effect >= UNDERGLOW_EFFECT_NUMBER) {
        return -EINVAL;
    }

    state.color = (struct zmk_led_hsb){.h = s->hue, .s = s->saturation, .b = s->brightness};
    state.animation_speed = s->speed;
    if (state.current_effect != s->effect) {
        state.current_effect = s->effect;
        state.animation_step = 0;
    }

    if (s->on && !state.on) {
        return zmk_rgb_underglow_on();
    }
    if (!s->on && state.on) {
        return zmk_rgb_underglow_off();
    }
    return zmk_rgb_underglow_save_state();
}

// Coming back from idle shows the battery bar. Each half has its own activity state, so a
// half shows its bar when it is used again (the left half also counts right-half key presses).
static int rgb_battery_bar_listener(const zmk_event_t *eh) {
    const struct zmk_activity_state_changed *ev = as_zmk_activity_state_changed(eh);
    if (ev != NULL && ev->state == ZMK_ACTIVITY_ACTIVE) {
        zmk_rgb_underglow_show_battery();
    }
    return ZMK_EV_EVENT_BUBBLE;
}

ZMK_LISTENER(rgb_battery_bar, rgb_battery_bar_listener);
ZMK_SUBSCRIPTION(rgb_battery_bar, zmk_activity_state_changed);

SYS_INIT(zmk_rgb_underglow_init, APPLICATION, CONFIG_APPLICATION_INIT_PRIORITY);
