/*
 * Copyright (c) 2024 The ZMK Contributors
 *
 * SPDX-License-Identifier: MIT
 */

// RPC over a Bluetooth GATT characteristic: the host writes requests (write with response) and
// gets responses and notifications as indications.
//
// Local changes: always listening (see rpc.c), on whichever connection wrote last rather than
// only the active profile's; a write that does not fit into the RX buffer is refused (the host
// retries) instead of spinning in the Bluetooth RX thread; indications use the negotiated ATT
// MTU (up to 64 bytes) instead of the link-layer data length.

#include <zephyr/device.h>
#include <zephyr/init.h>
#include <sys/types.h>
#include <zephyr/sys/atomic.h>
#include <zephyr/kernel.h>
#include <zephyr/bluetooth/conn.h>
#include <zephyr/bluetooth/gatt.h>
#include <zephyr/sys/ring_buffer.h>

#include <zmk/ble.h>
#include <zmk/event_manager.h>
#include <zmk/events/ble_active_profile_changed.h>
#include <zmk/studio/rpc.h>

#include "uuid.h"

#include <zephyr/logging/log.h>

LOG_MODULE_DECLARE(zmk_studio, CONFIG_ZMK_STUDIO_LOG_LEVEL);

static K_SEM_DEFINE(indicate_sem, 1, 1);

// The connection the last request came from; responses go there.
static struct bt_conn *rpc_conn;
static K_MUTEX_DEFINE(rpc_conn_mutex);

static struct bt_conn *get_rpc_conn(void) {
    k_mutex_lock(&rpc_conn_mutex, K_FOREVER);
    struct bt_conn *conn = rpc_conn ? bt_conn_ref(rpc_conn) : NULL;
    k_mutex_unlock(&rpc_conn_mutex);
    return conn;
}

static void set_rpc_conn(struct bt_conn *conn) {
    k_mutex_lock(&rpc_conn_mutex, K_FOREVER);
    if (rpc_conn != conn) {
        if (rpc_conn) {
            bt_conn_unref(rpc_conn);
        }
        rpc_conn = conn ? bt_conn_ref(conn) : NULL;
    }
    k_mutex_unlock(&rpc_conn_mutex);
}

static void rpc_ccc_cfg_changed(const struct bt_gatt_attr *attr, uint16_t value) {
    ARG_UNUSED(attr);

    bool notif_enabled = (value == BT_GATT_CCC_INDICATE);

    LOG_INF("RPC Notifications %s", notif_enabled ? "enabled" : "disabled");

#if CONFIG_ZMK_STUDIO_TRANSPORT_BLE_PREF_LATENCY < CONFIG_BT_PERIPHERAL_PREF_LATENCY
    struct bt_conn *conn = zmk_ble_active_profile_conn();
    if (conn) {
        uint8_t latency = notif_enabled ? CONFIG_ZMK_STUDIO_TRANSPORT_BLE_PREF_LATENCY
                                        : CONFIG_BT_PERIPHERAL_PREF_LATENCY;

        int ret = bt_conn_le_param_update(
            conn,
            BT_LE_CONN_PARAM(CONFIG_BT_PERIPHERAL_PREF_MIN_INT, CONFIG_BT_PERIPHERAL_PREF_MAX_INT,
                             latency, CONFIG_BT_PERIPHERAL_PREF_TIMEOUT));
        if (ret < 0) {
            LOG_WRN("Failed to request lower latency while studio is active (%d)", ret);
        }

        bt_conn_unref(conn);
    }
#endif
}

static ssize_t read_rpc_resp(struct bt_conn *conn, const struct bt_gatt_attr *attr, void *buf,
                             uint16_t len, uint16_t offset) {

    LOG_DBG("Read response for length %d at offset %d", len, offset);
    return 0;
}

static ssize_t write_rpc_req(struct bt_conn *conn, const struct bt_gatt_attr *attr, const void *buf,
                             uint16_t len, uint16_t offset, uint8_t flags) {
    struct ring_buf *rpc_buf = zmk_rpc_get_rx_buf();

    if (!zmk_rpc_rx_accept(ZMK_TRANSPORT_BLE) || ring_buf_space_get(rpc_buf) < len) {
        // Busy with another transport, or the previous request is still being read.
        return BT_GATT_ERR(BT_ATT_ERR_INSUFFICIENT_RESOURCES);
    }

    set_rpc_conn(conn);
    ring_buf_put(rpc_buf, buf, len);
    zmk_rpc_rx_notify();

    return len;
}

BT_GATT_SERVICE_DEFINE(
    rpc_interface, BT_GATT_PRIMARY_SERVICE(BT_UUID_DECLARE_128(ZMK_STUDIO_BT_SERVICE_UUID)),
    BT_GATT_CHARACTERISTIC(BT_UUID_DECLARE_128(ZMK_STUDIO_BT_RPC_CHRC_UUID),
                           BT_GATT_CHRC_WRITE | BT_GATT_CHRC_READ | BT_GATT_CHRC_INDICATE,
                           BT_GATT_PERM_READ_ENCRYPT | BT_GATT_PERM_WRITE_ENCRYPT, read_rpc_resp,
                           write_rpc_req, NULL),
    BT_GATT_CCC(rpc_ccc_cfg_changed, BT_GATT_PERM_READ_ENCRYPT | BT_GATT_PERM_WRITE_ENCRYPT));

static uint8_t indicate_buffer[64];

static uint16_t get_notify_size_for_conn(struct bt_conn *conn) {
    // ATT payload of one indication: MTU minus opcode and handle.
    return MIN(bt_gatt_get_mtu(conn) - 3, sizeof(indicate_buffer));
}

static int gatt_start_rx() { return 0; }

static int gatt_stop_rx(void) { return 0; }

static void indicate_cb(struct bt_conn *conn, struct bt_gatt_indicate_params *params, uint8_t err);

static struct bt_gatt_indicate_params rpc_indicate_params = {
    .attr = &rpc_interface.attrs[1],
    .data = indicate_buffer,
    .func = indicate_cb,
};

static void notif_rpc_tx_cb(struct k_work *work) {
    struct bt_conn *conn = get_rpc_conn();
    struct ring_buf *tx_buf = zmk_rpc_get_tx_buf();

    if (!conn) {
        LOG_WRN("No connection for queued data, dropping");
        zmk_rpc_tx_discard();
        return;
    }

    uint16_t notify_size = get_notify_size_for_conn(conn);

    if (ring_buf_size_get(tx_buf) > 0 && k_sem_take(&indicate_sem, K_NO_WAIT) == 0) {
        uint16_t added = ring_buf_get(tx_buf, indicate_buffer, notify_size);

        rpc_indicate_params.len = added;

        int err = bt_gatt_indicate(conn, &rpc_indicate_params);
        if (err < 0) {
            // Host not subscribed or gone: drop the rest of the message.
            LOG_WRN("Failed to indicate the response %d", err);
            zmk_rpc_tx_discard();
            k_sem_give(&indicate_sem);
        }
    }

    bt_conn_unref(conn);
}

static K_WORK_DEFINE(notify_tx_work, notif_rpc_tx_cb);

struct gatt_write_state {
    size_t pending_notify;
};

static void indicate_cb(struct bt_conn *conn, struct bt_gatt_indicate_params *params, uint8_t err) {
    k_sem_give(&indicate_sem);
    k_work_submit(&notify_tx_work);
}

static void gatt_tx_notify(struct ring_buf *tx_buf, size_t added, bool msg_done, void *user_data) {
    struct gatt_write_state *state = (struct gatt_write_state *)user_data;

    state->pending_notify += added;

    if (msg_done || state->pending_notify >= sizeof(indicate_buffer)) {
        k_work_submit(&notify_tx_work);
        state->pending_notify = 0;
    }
}

static struct gatt_write_state tx_state = {};

static void *gatt_tx_user_data(void) {
    memset(&tx_state, 0, sizeof(tx_state));

    return &tx_state;
}

ZMK_RPC_TRANSPORT(gatt, ZMK_TRANSPORT_BLE, gatt_start_rx, gatt_stop_rx, gatt_tx_user_data,
                  gatt_tx_notify);

static void rpc_disconnected(struct bt_conn *conn, uint8_t reason) {
    k_mutex_lock(&rpc_conn_mutex, K_FOREVER);
    if (rpc_conn == conn) {
        bt_conn_unref(rpc_conn);
        rpc_conn = NULL;
    }
    k_mutex_unlock(&rpc_conn_mutex);
}

BT_CONN_CB_DEFINE(rpc_conn_callbacks) = {
    .disconnected = rpc_disconnected,
};

static int gatt_rpc_listener(const zmk_event_t *eh) {
#if IS_ENABLED(CONFIG_ZMK_STUDIO_LOCK_ON_DISCONNECT)
    struct bt_conn *conn = zmk_ble_active_profile_conn();

    if (!conn) {
        zmk_studio_core_lock();
    } else {
        bt_conn_unref(conn);
    }
#endif

    return 0;
}

ZMK_LISTENER(gatt_rpc_listener, gatt_rpc_listener);
ZMK_SUBSCRIPTION(gatt_rpc_listener, zmk_ble_active_profile_changed);
