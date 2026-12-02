/*
 * Copyright (c) 2020 The ZMK Contributors
 *
 * SPDX-License-Identifier: MIT
 */

#include <zephyr/device.h>
#include <zephyr/devicetree.h>
#include <zephyr/init.h>
#include <zephyr/kernel.h>
#include <zephyr/drivers/sensor.h>
#include <stdlib.h>
#include <zephyr/bluetooth/services/bas.h>

#include <zephyr/logging/log.h>

LOG_MODULE_DECLARE(zmk, CONFIG_ZMK_LOG_LEVEL);

#include <zmk/event_manager.h>
#include <zmk/battery.h>
#include <zmk/events/battery_state_changed.h>
#include <zmk/events/activity_state_changed.h>
#include <zmk/activity.h>
#include <zmk/workqueue.h>
#include <zmk/device_config.h>

static uint8_t last_state_of_charge = 0;

uint8_t zmk_battery_state_of_charge(void) { return last_state_of_charge; }

// Local addition: the battery voltage, shown by the management app instead of the percentage.
// A change of at least this much raises zmk_battery_state_changed even when the percentage
// stays the same (one percent is about 7.5 mV).
#define BATTERY_MV_REPORT_STEP 10

static uint16_t last_millivolts = 0;
static uint16_t reported_millivolts = 0;

uint16_t zmk_battery_millivolts(void) { return last_millivolts; }

// The battery bar (rgb_underglow.c) lights the LEDs for a few seconds when the keyboard becomes
// active. A reading taken meanwhile sags by up to about 0.15 V, so the first one after idle
// waits until the bar is over.
#if IS_ENABLED(CONFIG_ZMK_RGB_UNDERGLOW)
#define BATTERY_FIRST_READING_AFTER_IDLE                                                           \
    (zmk_device_config()->battery_bar_ms ? K_MSEC(zmk_device_config()->battery_bar_ms + 1000)     \
                                         : K_NO_WAIT)
#else
#define BATTERY_FIRST_READING_AFTER_IDLE K_NO_WAIT
#endif

#if DT_HAS_CHOSEN(zmk_battery)
static const struct device *const battery = DEVICE_DT_GET(DT_CHOSEN(zmk_battery));
#else
#warning                                                                                           \
    "Using a node labeled BATTERY for the battery sensor is deprecated. Set a zmk,battery chosen node instead. (Ignore this if you don't have a battery sensor.)"
static const struct device *battery;
#endif

#if IS_ENABLED(CONFIG_ZMK_BATTERY_REPORTING_FETCH_MODE_LITHIUM_VOLTAGE)
// Local change: a LiPo's discharge curve instead of a straight line from 3.45 V to 4.20 V; the
// same table as lithium_ion_mv_to_pct in module/drivers/sensor/battery/battery_common.c.
static const struct {
    int16_t mv;
    uint8_t pct;
} lipo_curve[] = {
    {4200, 100}, {4150, 95}, {4110, 90}, {4080, 85}, {4020, 80}, {3980, 75}, {3950, 70},
    {3910, 65},  {3870, 60}, {3850, 55}, {3840, 50}, {3820, 45}, {3800, 40}, {3790, 35},
    {3770, 30},  {3750, 25}, {3730, 20}, {3710, 15}, {3690, 10}, {3610, 5},  {3270, 0},
};

static uint8_t lithium_ion_mv_to_pct(int16_t bat_mv) {
    if (bat_mv >= lipo_curve[0].mv) {
        return 100;
    }
    for (size_t i = 1; i < ARRAY_SIZE(lipo_curve); i++) {
        if (bat_mv >= lipo_curve[i].mv) {
            int hi_mv = lipo_curve[i - 1].mv, lo_mv = lipo_curve[i].mv;
            int hi_pct = lipo_curve[i - 1].pct, lo_pct = lipo_curve[i].pct;
            return lo_pct + (bat_mv - lo_mv) * (hi_pct - lo_pct) / (hi_mv - lo_mv);
        }
    }
    return 0;
}

#endif // IS_ENABLED(CONFIG_ZMK_BATTERY_REPORTING_FETCH_MODE_LITHIUM_VOLTAGE)

static int zmk_battery_update(const struct device *battery) {
    struct sensor_value state_of_charge;
    int rc;

#if IS_ENABLED(CONFIG_ZMK_BATTERY_REPORTING_FETCH_MODE_STATE_OF_CHARGE)

    rc = sensor_sample_fetch_chan(battery, SENSOR_CHAN_GAUGE_STATE_OF_CHARGE);
    if (rc != 0) {
        LOG_DBG("Failed to fetch battery values: %d", rc);
        return rc;
    }

    rc = sensor_channel_get(battery, SENSOR_CHAN_GAUGE_STATE_OF_CHARGE, &state_of_charge);

    if (rc != 0) {
        LOG_DBG("Failed to get battery state of charge: %d", rc);
        return rc;
    }

    // Local addition: the drivers compute the voltage with every fetch.
    struct sensor_value voltage;
    uint16_t mv = 0;
    if (sensor_channel_get(battery, SENSOR_CHAN_GAUGE_VOLTAGE, &voltage) == 0) {
        mv = voltage.val1 * 1000 + (voltage.val2 / 1000);
    }
#elif IS_ENABLED(CONFIG_ZMK_BATTERY_REPORTING_FETCH_MODE_LITHIUM_VOLTAGE)
    rc = sensor_sample_fetch_chan(battery, SENSOR_CHAN_VOLTAGE);
    if (rc != 0) {
        LOG_DBG("Failed to fetch battery values: %d", rc);
        return rc;
    }

    struct sensor_value voltage;
    rc = sensor_channel_get(battery, SENSOR_CHAN_VOLTAGE, &voltage);

    if (rc != 0) {
        LOG_DBG("Failed to get battery voltage: %d", rc);
        return rc;
    }

    uint16_t mv = voltage.val1 * 1000 + (voltage.val2 / 1000);
    state_of_charge.val1 = lithium_ion_mv_to_pct(mv);

    LOG_DBG("State of change %d from %d mv", state_of_charge.val1, mv);
#else
#error "Not a supported reporting fetch mode"
#endif

    last_millivolts = mv;
    bool mv_moved = abs((int)mv - (int)reported_millivolts) >= BATTERY_MV_REPORT_STEP;

    if (last_state_of_charge != state_of_charge.val1 || mv_moved) {
        last_state_of_charge = state_of_charge.val1;
        reported_millivolts = mv;

        rc = raise_zmk_battery_state_changed((struct zmk_battery_state_changed){
            .state_of_charge = last_state_of_charge, .millivolts = mv});

        if (rc != 0) {
            LOG_ERR("Failed to raise battery state changed event: %d", rc);
            return rc;
        }
    }

#if IS_ENABLED(CONFIG_BT_BAS)
    if (bt_bas_get_battery_level() != last_state_of_charge) {
        LOG_DBG("Setting BAS GATT battery level to %d.", last_state_of_charge);

        rc = bt_bas_set_battery_level(last_state_of_charge);

        if (rc != 0) {
            LOG_WRN("Failed to set BAS GATT battery level (err %d)", rc);
            return rc;
        }
    }
#endif

    return rc;
}

static void zmk_battery_work(struct k_work *work) {
    int rc = zmk_battery_update(battery);

    if (rc != 0) {
        LOG_DBG("Failed to update battery value: %d.", rc);
    }
}

K_WORK_DEFINE(battery_work, zmk_battery_work);

static void zmk_battery_timer(struct k_timer *timer) {
    k_work_submit_to_queue(zmk_workqueue_lowprio_work_q(), &battery_work);
}

K_TIMER_DEFINE(battery_timer, zmk_battery_timer, NULL);

static void zmk_battery_start_reporting(k_timeout_t first) {
    if (device_is_ready(battery)) {
        k_timer_start(&battery_timer, first, K_SECONDS(zmk_device_config()->battery_interval_s));
    }
}

// Local addition (device settings): restarts the readings with the interval in effect now.
void zmk_battery_interval_changed(void) {
    if (zmk_activity_get_state() == ZMK_ACTIVITY_ACTIVE) {
        zmk_battery_start_reporting(K_NO_WAIT);
    }
}

static int zmk_battery_init(void) {
#if !DT_HAS_CHOSEN(zmk_battery)
    battery = device_get_binding("BATTERY");

    if (battery == NULL) {
        return -ENODEV;
    }

    LOG_WRN("Finding battery device labeled BATTERY is deprecated. Use zmk,battery chosen node.");
#endif

    if (!device_is_ready(battery)) {
        LOG_ERR("Battery device \"%s\" is not ready", battery->name);
        return -ENODEV;
    }

    zmk_battery_start_reporting(K_NO_WAIT);
    return 0;
}

static int battery_event_listener(const zmk_event_t *eh) {

    if (as_zmk_activity_state_changed(eh)) {
        switch (zmk_activity_get_state()) {
        case ZMK_ACTIVITY_ACTIVE:
            zmk_battery_start_reporting(BATTERY_FIRST_READING_AFTER_IDLE);
            return 0;
        case ZMK_ACTIVITY_IDLE:
        case ZMK_ACTIVITY_SLEEP:
            k_timer_stop(&battery_timer);
            return 0;
        default:
            break;
        }
    }
    return -ENOTSUP;
}

ZMK_LISTENER(battery, battery_event_listener);

ZMK_SUBSCRIPTION(battery, zmk_activity_state_changed);

SYS_INIT(zmk_battery_init, APPLICATION, CONFIG_APPLICATION_INIT_PRIORITY);
