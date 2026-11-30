/*
 * Copyright (c) 2024 The ZMK Contributors
 *
 * SPDX-License-Identifier: MIT
 */

// RPC core: decodes requests from the RX ring buffer, dispatches them to the subsystems and
// encodes responses and notifications into the TX ring buffer, which the transport drains.
//
// Local changes from upstream (management app, see docs/management-app-plan.md):
// - Replies go to the transport the request came from (USB serial or Bluetooth), not to the
//   transport of the selected output endpoint, and all transports listen all the time.
// - Writing into a full TX buffer waits (sleeping) for the transport with a timeout instead of
//   spinning, and a failed message is dropped cleanly (mutex released, buffer emptied).
// - Notifications are sent from their own thread: events are raised on the system work queue,
//   which also drains the Bluetooth transport, so sending from there could deadlock.

#include "msg_framing.h"

#include <pb_encode.h>
#include <pb_decode.h>

#include <zephyr/init.h>
#include <zephyr/kernel.h>
#include <zephyr/spinlock.h>
#include <zephyr/sys/atomic.h>
#include <zephyr/debug/thread_analyzer.h>
#include <zephyr/logging/log.h>

LOG_MODULE_REGISTER(zmk_studio, CONFIG_ZMK_STUDIO_LOG_LEVEL);

#include <zmk/event_manager.h>
#include <zmk/studio/core.h>
#include <zmk/studio/rpc.h>

ZMK_EVENT_IMPL(zmk_studio_rpc_notification);

// How long a message may wait for room in the TX buffer before it is dropped (host gone).
#define TX_STALL_TIMEOUT_MS 1000

static struct zmk_rpc_subsystem *find_subsystem_for_choice(uint8_t choice) {
    STRUCT_SECTION_FOREACH(zmk_rpc_subsystem, sub) {
        if (sub->subsystem_choice == choice) {
            return sub;
        }
    }

    return NULL;
}

zmk_studio_Response zmk_rpc_subsystem_delegate_to_subs(const struct zmk_rpc_subsystem *subsys,
                                                       const zmk_studio_Request *req,
                                                       uint8_t which_req) {
    LOG_DBG("Got subsystem func for %d", subsys->subsystem_choice);

    for (int i = subsys->handlers_start_index; i <= subsys->handlers_end_index; i++) {
        struct zmk_rpc_subsystem_handler *sub_handler;
        STRUCT_SECTION_GET(zmk_rpc_subsystem_handler, i, &sub_handler);
        if (sub_handler->request_choice == which_req) {
            if (sub_handler->security == ZMK_STUDIO_RPC_HANDLER_SECURED &&
                zmk_studio_core_get_lock_state() != ZMK_STUDIO_CORE_LOCK_STATE_UNLOCKED) {
                return ZMK_RPC_RESPONSE(meta, simple_error,
                                        zmk_meta_ErrorConditions_UNLOCK_REQUIRED);
            }
            return sub_handler->func(req);
        }
    }
    LOG_ERR("No handler func found for %d", which_req);
    return ZMK_RPC_RESPONSE(meta, simple_error, zmk_meta_ErrorConditions_RPC_NOT_FOUND);
}

static zmk_studio_Response handle_request(const zmk_studio_Request *req) {
    zmk_studio_core_reschedule_lock_timeout();
    struct zmk_rpc_subsystem *sub = find_subsystem_for_choice(req->which_subsystem);
    zmk_studio_Response resp;
    if (sub) {
        resp = sub->func(sub, req);
    } else {
        LOG_WRN("No subsystem found for choice %d", req->which_subsystem);
        resp = ZMK_RPC_RESPONSE(meta, simple_error, zmk_meta_ErrorConditions_RPC_NOT_FOUND);
    }

    resp.type.request_response.request_id = req->request_id;

    return resp;
}

RING_BUF_DECLARE(rpc_rx_buf, CONFIG_ZMK_STUDIO_RPC_RX_BUF_SIZE);

static K_SEM_DEFINE(rpc_rx_sem, 0, 1);

static enum studio_framing_state rpc_framing_state;

// Serialises whole messages into the TX buffer.
static K_MUTEX_DEFINE(rpc_transport_mutex);

// Guards selected_transport; taken from transport ISRs too.
static struct k_spinlock transport_lock;
static struct zmk_rpc_transport *selected_transport;
// Set while a message is being written, so no other transport takes over mid-message.
static atomic_t tx_busy;

struct ring_buf *zmk_rpc_get_rx_buf(void) { return &rpc_rx_buf; }

void zmk_rpc_rx_notify(void) { k_sem_give(&rpc_rx_sem); }

static struct zmk_rpc_transport *find_transport(enum zmk_transport transport) {
    STRUCT_SECTION_FOREACH(zmk_rpc_transport, t) {
        if (t->transport == transport) {
            return t;
        }
    }
    return NULL;
}

bool zmk_rpc_rx_accept(enum zmk_transport transport) {
    k_spinlock_key_t key = k_spin_lock(&transport_lock);
    bool accept = true;

    if (!selected_transport || selected_transport->transport != transport) {
        bool idle = ring_buf_is_empty(&rpc_rx_buf) &&
                    rpc_framing_state == FRAMING_STATE_IDLE && !atomic_get(&tx_busy);
        struct zmk_rpc_transport *t = idle ? find_transport(transport) : NULL;
        if (t) {
            LOG_DBG("RPC transport is now %d", transport);
            selected_transport = t;
        } else {
            accept = false;
        }
    }

    k_spin_unlock(&transport_lock, key);
    return accept;
}

static struct zmk_rpc_transport *get_selected_transport(void) {
    k_spinlock_key_t key = k_spin_lock(&transport_lock);
    struct zmk_rpc_transport *t = selected_transport;
    k_spin_unlock(&transport_lock, key);
    return t;
}

static bool rpc_read_cb(pb_istream_t *stream, uint8_t *buf, size_t count) {
    uint32_t write_offset = 0;

    do {
        uint8_t *buffer;
        uint32_t len = ring_buf_get_claim(&rpc_rx_buf, &buffer, count - write_offset);

        if (len > 0) {
            for (int i = 0; i < len; i++) {
                if (studio_framing_process_byte(&rpc_framing_state, buffer[i])) {
                    buf[write_offset++] = buffer[i];
                }
            }
        } else {
            k_sem_take(&rpc_rx_sem, K_FOREVER);
        }

        ring_buf_get_finish(&rpc_rx_buf, len);
    } while (write_offset < count && rpc_framing_state != FRAMING_STATE_EOF);

    if (rpc_framing_state == FRAMING_STATE_EOF) {
        stream->bytes_left = 0;
        return false;
    } else {
        return true;
    }
}

static pb_istream_t pb_istream_for_rx_ring_buf() {
    pb_istream_t stream = {&rpc_read_cb, NULL, SIZE_MAX};
    return stream;
}

RING_BUF_DECLARE(rpc_tx_buf, CONFIG_ZMK_STUDIO_RPC_TX_BUF_SIZE);

struct ring_buf *zmk_rpc_get_tx_buf(void) { return &rpc_tx_buf; }

void zmk_rpc_tx_discard(void) {
    // The transports drain the buffer from ISRs and the system work queue.
    unsigned int key = irq_lock();
    ring_buf_reset(&rpc_tx_buf);
    irq_unlock(key);
}

struct tx_state {
    struct zmk_rpc_transport *transport;
    void *user_data;
};

// Puts bytes into the TX buffer, waiting for the transport to make room.
static bool tx_put(struct tx_state *state, const uint8_t *data, size_t len, bool escape) {
    int64_t stall_start = 0;
    size_t done = 0;

    while (done < len) {
        uint8_t b = data[done];
        bool needs_escape =
            escape && (b == FRAMING_SOF || b == FRAMING_ESC || b == FRAMING_EOF);
        uint8_t pair[2] = {FRAMING_ESC, b};
        uint32_t need = needs_escape ? 2 : 1;

        if (ring_buf_space_get(&rpc_tx_buf) < need) {
            // Full: let the transport send, then retry.
            state->transport->tx_notify(&rpc_tx_buf, 0, true, state->user_data);
            if (stall_start == 0) {
                stall_start = k_uptime_get();
            } else if (k_uptime_get() - stall_start > TX_STALL_TIMEOUT_MS) {
                LOG_WRN("RPC transport stalled, dropping the message");
                return false;
            }
            k_sleep(K_MSEC(1));
            continue;
        }

        stall_start = 0;
        ring_buf_put(&rpc_tx_buf, needs_escape ? pair : &pair[1], need);
        state->transport->tx_notify(&rpc_tx_buf, need, false, state->user_data);
        done++;
    }

    return true;
}

static bool rpc_tx_buffer_write(pb_ostream_t *stream, const uint8_t *buf, size_t count) {
    return tx_put((struct tx_state *)stream->state, buf, count, true);
}

static int send_response(const zmk_studio_Response *resp) {
    int ret = 0;

    k_mutex_lock(&rpc_transport_mutex, K_FOREVER);
    atomic_set(&tx_busy, 1);

    struct tx_state state = {.transport = get_selected_transport()};
    if (!state.transport) {
        // No host has talked to us yet: nowhere to send to.
        goto exit;
    }

    state.user_data = state.transport->tx_user_data ? state.transport->tx_user_data() : NULL;

    pb_ostream_t stream = {&rpc_tx_buffer_write, &state, SIZE_MAX, 0};
    uint8_t framing_byte = FRAMING_SOF;

    if (!tx_put(&state, &framing_byte, 1, false) ||
        !pb_encode(&stream, &zmk_studio_Response_msg, resp)) {
        // The host only ever sees part of this frame; the next SOF starts a new one.
        zmk_rpc_tx_discard();
        ret = -EIO;
        goto exit;
    }

    framing_byte = FRAMING_EOF;
    if (!tx_put(&state, &framing_byte, 1, false)) {
        zmk_rpc_tx_discard();
        ret = -EIO;
        goto exit;
    }

    state.transport->tx_notify(&rpc_tx_buf, 0, true, state.user_data);

exit:
    atomic_set(&tx_busy, 0);
    k_mutex_unlock(&rpc_transport_mutex);
    return ret;
}

static void rpc_main(void) {
    for (;;) {
        pb_istream_t stream = pb_istream_for_rx_ring_buf();
        zmk_studio_Request req = zmk_studio_Request_init_zero;
#if IS_ENABLED(CONFIG_THREAD_ANALYZER)
        thread_analyzer_print(0);
#endif // IS_ENABLED(CONFIG_THREAD_ANALYZER)
        bool status = pb_decode(&stream, &zmk_studio_Request_msg, &req);

        rpc_framing_state = FRAMING_STATE_IDLE;

        if (status) {
            zmk_studio_Response resp = handle_request(&req);

            int err = send_response(&resp);
#if IS_ENABLED(CONFIG_THREAD_ANALYZER)
            thread_analyzer_print(0);
#endif // IS_ENABLED(CONFIG_THREAD_ANALYZER)
            if (err < 0) {
                LOG_ERR("Failed to send the RPC response %d", err);
            }
        } else {
            LOG_DBG("Decode failed");
        }
    }
}

K_THREAD_DEFINE(studio_rpc_thread, CONFIG_ZMK_STUDIO_RPC_THREAD_STACK_SIZE, rpc_main, NULL, NULL,
                NULL, K_LOWEST_APPLICATION_THREAD_PRIO, 0, 0);

K_MSGQ_DEFINE(rpc_notification_msgq, sizeof(zmk_studio_Notification),
              CONFIG_ZMK_STUDIO_RPC_NOTIFICATION_QUEUE_SIZE, 4);

static void rpc_notification_main(void) {
    for (;;) {
        zmk_studio_Response resp = zmk_studio_Response_init_zero;
        resp.which_type = zmk_studio_Response_notification_tag;
        k_msgq_get(&rpc_notification_msgq, &resp.type.notification, K_FOREVER);

        int err = send_response(&resp);
        if (err < 0) {
            LOG_WRN("Failed to send an RPC notification %d", err);
        }
    }
}

K_THREAD_DEFINE(studio_rpc_notification_thread, CONFIG_ZMK_STUDIO_RPC_NOTIFICATION_STACK_SIZE,
                rpc_notification_main, NULL, NULL, NULL, K_LOWEST_APPLICATION_THREAD_PRIO, 0, 0);

static int zmk_rpc_init(void) {
    int prev_choice = -1;
    struct zmk_rpc_subsystem *prev_sub = NULL;
    int i = 0;

    STRUCT_SECTION_FOREACH(zmk_rpc_subsystem_handler, handler) {
        struct zmk_rpc_subsystem *sub = find_subsystem_for_choice(handler->subsystem_choice);

        __ASSERT(sub != NULL, "RPC Handler for unknown subsystem choice %d",
                 handler->subsystem_choice);

        if (prev_choice < 0) {
            sub->handlers_start_index = i;
        } else if ((prev_choice != handler->subsystem_choice) && prev_sub) {
            prev_sub->handlers_end_index = i - 1;
            sub->handlers_start_index = i;
        }

        prev_choice = handler->subsystem_choice;
        prev_sub = sub;
        i++;
    }

    if (prev_sub) {
        prev_sub->handlers_end_index = i - 1;
    }

    STRUCT_SECTION_FOREACH(zmk_rpc_transport, t) {
        if (t->rx_start) {
            t->rx_start();
        }
    }

    return 0;
}

SYS_INIT(zmk_rpc_init, APPLICATION, CONFIG_APPLICATION_INIT_PRIORITY);

void zmk_rpc_queue_notification(const zmk_studio_Notification *n) {
    if (!get_selected_transport()) {
        return;
    }
    if (k_msgq_put(&rpc_notification_msgq, n, K_NO_WAIT) < 0) {
        LOG_WRN("RPC notification queue full, dropping a notification");
    }
}

static int studio_rpc_listener_cb(const zmk_event_t *eh) {
    struct zmk_studio_rpc_notification *rpc_notify = as_zmk_studio_rpc_notification(eh);
    if (rpc_notify) {
        zmk_rpc_queue_notification(&rpc_notify->notification);
        return ZMK_EV_EVENT_BUBBLE;
    }

    zmk_studio_Notification n = zmk_studio_Notification_init_zero;
    STRUCT_SECTION_FOREACH(zmk_rpc_event_mapper, mapper) {
        int ret = mapper->func(eh, &n);
        if (ret >= 0) {
            zmk_rpc_queue_notification(&n);
            break;
        }
    }

    return ZMK_EV_EVENT_BUBBLE;
}

ZMK_LISTENER(studio_rpc, studio_rpc_listener_cb);
ZMK_SUBSCRIPTION(studio_rpc, zmk_studio_rpc_notification);
