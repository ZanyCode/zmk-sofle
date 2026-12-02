/*
 * Copyright (c) 2021 The ZMK Contributors
 *
 * SPDX-License-Identifier: MIT
 */

#include <errno.h>
#include <zephyr/drivers/sensor.h>
#include <zephyr/sys/util.h>

#include "battery_common.h"

int battery_channel_get(const struct battery_value *value, enum sensor_channel chan,
                        struct sensor_value *val_out) {
    switch (chan) {
    case SENSOR_CHAN_GAUGE_VOLTAGE:
        val_out->val1 = value->millivolts / 1000;
        val_out->val2 = (value->millivolts % 1000) * 1000U;
        break;

    case SENSOR_CHAN_GAUGE_STATE_OF_CHARGE:
        val_out->val1 = value->state_of_charge;
        val_out->val2 = 0;
        break;

    default:
        return -ENOTSUP;
    }

    return 0;
}

// Local change: a LiPo's discharge curve instead of upstream's straight line from 3.45 V to
// 4.20 V, which was about right above 50 % and far too optimistic below (it showed 30 % at
// 3.675 V, where a LiPo has about 10 % left). Resting voltage per 5 %, interpolated in between;
// keep in step with the copy in app/src/battery.c.
static const struct {
    int16_t mv;
    uint8_t pct;
} lipo_curve[] = {
    {4200, 100}, {4150, 95}, {4110, 90}, {4080, 85}, {4020, 80}, {3980, 75}, {3950, 70},
    {3910, 65},  {3870, 60}, {3850, 55}, {3840, 50}, {3820, 45}, {3800, 40}, {3790, 35},
    {3770, 30},  {3750, 25}, {3730, 20}, {3710, 15}, {3690, 10}, {3610, 5},  {3270, 0},
};

uint8_t lithium_ion_mv_to_pct(int16_t bat_mv) {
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