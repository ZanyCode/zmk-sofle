/*
 * Copyright (c) 2020 The ZMK Contributors
 *
 * SPDX-License-Identifier: MIT
 */

#define DT_DRV_COMPAT zmk_combos

#include <zephyr/device.h>
#include <zephyr/logging/log.h>
#include <zephyr/settings/settings.h>
#include <zephyr/sys/dlist.h>
#include <zephyr/sys/util.h>
#include <zephyr/kernel.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <drivers/behavior.h>

#include <zmk/behavior.h>
#include <zmk/combos.h>
#include <zmk/event_manager.h>
#include <zmk/events/position_state_changed.h>
#include <zmk/events/keycode_state_changed.h>
#include <zmk/hid.h>
#include <zmk/matrix.h>
#include <zmk/keymap.h>
#include <zmk/virtual_key_position.h>

LOG_MODULE_DECLARE(zmk, CONFIG_ZMK_LOG_LEVEL);

#if DT_HAS_COMPAT_STATUS_OKAY(DT_DRV_COMPAT) || IS_ENABLED(CONFIG_ZMK_COMBO_RUNTIME)

#if CONFIG_ZMK_COMBO_MAX_KEYS_PER_COMBO > 0

#warning                                                                                           \
    "CONFIG_ZMK_COMBO_MAX_KEYS_PER_COMBO is deprecated, and is auto-calculated from the devicetree now."

#endif

#if CONFIG_ZMK_COMBO_MAX_COMBOS_PER_KEY > 0

#warning "CONFIG_ZMK_COMBO_MAX_COMBOS_PER_KEY is deprecated, and is auto-calculated."

#endif

#if DT_HAS_COMPAT_STATUS_OKAY(DT_DRV_COMPAT)
#define COMBOS_KEYS_BYTE_ARRAY(node_id)                                                            \
    uint8_t _CONCAT(combo_prop_, node_id)[DT_PROP_LEN(node_id, key_positions)];

#define DT_MAX_COMBO_KEYS sizeof(union {DT_INST_FOREACH_CHILD(0, COMBOS_KEYS_BYTE_ARRAY)})
#else
#define DT_MAX_COMBO_KEYS 0
#endif

#if IS_ENABLED(CONFIG_ZMK_COMBO_RUNTIME)
#define MAX_COMBO_KEYS ZMK_COMBO_MAX_KEYS
BUILD_ASSERT(DT_MAX_COMBO_KEYS <= ZMK_COMBO_MAX_KEYS,
             "A devicetree combo has more keys than CONFIG_ZMK_COMBO_RUNTIME_MAX_KEYS");
#else
#define MAX_COMBO_KEYS MAX(DT_MAX_COMBO_KEYS, 1)
#endif

// Local change for the management app: combos live in numbered slots in RAM (the devicetree's
// first), and the engine runs on `combos`, a copy sorted by key count that is rebuilt from the
// slots when no key is held. Without CONFIG_ZMK_COMBO_RUNTIME the slots never change.
struct combo_slot {
    bool used;
    bool dirty; // changed since the last save
    uint8_t positions_count;
    uint8_t positions[MAX_COMBO_KEYS];
    bool slow_release;
    int32_t timeout_ms;
    int32_t require_prior_idle_ms;
    uint32_t layer_mask;
    struct zmk_behavior_binding behavior;
#if IS_ENABLED(CONFIG_ZMK_COMBO_RUNTIME)
    char name[ZMK_COMBO_NAME_LEN];
#endif
};

struct combo_cfg {
    int32_t key_positions[MAX_COMBO_KEYS];
    int16_t key_position_len;
    int16_t require_prior_idle_ms;
    int32_t timeout_ms;
    uint32_t layer_mask;
    struct zmk_behavior_binding behavior;
    // if slow release is set, the combo releases when the last key is released.
    // otherwise, the combo releases when the first key is released.
    bool slow_release;
};

struct active_combo {
    uint16_t combo_idx;
    // key_positions_pressed is filled with key_positions when the combo is pressed.
    // The keys are removed from this array when they are released.
    // Once this array is empty, the behavior is released.
    uint16_t key_positions_pressed_count;
    struct zmk_position_state_changed_event key_positions_pressed[MAX_COMBO_KEYS];
};

#define PROP_BIT_AT_IDX(n, prop, idx) BIT(DT_PROP_BY_IDX(n, prop, idx))

#define NODE_PROP_BITMASK(n, prop)                                                                 \
    COND_CODE_1(DT_NODE_HAS_PROP(n, prop),                                                         \
                (DT_FOREACH_PROP_ELEM_SEP(n, prop, PROP_BIT_AT_IDX, (|))), (0))

#if IS_ENABLED(CONFIG_ZMK_COMBO_RUNTIME)
#define COMBO_SLOT_NAME(n) .name = DT_NODE_FULL_NAME(n),
#else
#define COMBO_SLOT_NAME(n)
#endif

#define COMBO_SLOT(n)                                                                              \
    {                                                                                              \
        .used = true,                                                                              \
        .positions = DT_PROP(n, key_positions),                                                    \
        .positions_count = DT_PROP_LEN(n, key_positions),                                          \
        .timeout_ms = DT_PROP(n, timeout_ms),                                                      \
        .require_prior_idle_ms = DT_PROP(n, require_prior_idle_ms),                                \
        .behavior = ZMK_KEYMAP_EXTRACT_BINDING(0, n),                                              \
        .slow_release = DT_PROP(n, slow_release),                                                  \
        .layer_mask = NODE_PROP_BITMASK(n, layers),                                                \
        COMBO_SLOT_NAME(n)},

// The devicetree's combos: the defaults of the first slots.
static const struct combo_slot dt_slots[] = {
#if DT_HAS_COMPAT_STATUS_OKAY(DT_DRV_COMPAT)
    DT_INST_FOREACH_CHILD(0, COMBO_SLOT)
#endif
};

#define DT_SLOTS_LEN (sizeof(dt_slots) / sizeof(dt_slots[0]))

static struct combo_slot slots[ZMK_COMBOS_LEN];
// Guards the slots: the engine reads them on the system work queue (rebuild), settings are read
// on the thread that loads or discards them. Settings I/O never runs on the work queue: at boot
// the thread loading settings holds the settings lock and waits for the work queue.
static K_MUTEX_DEFINE(slots_lock);

// What the engine runs on: the slots in use, shortest key lists first (see rebuild()).
static struct combo_cfg combos[ZMK_COMBOS_LEN];
static uint16_t combos_len;
static bool rebuild_pending;

// We need at least 4 bytes to avoid alignment issues
#define BYTES_FOR_COMBOS_MASK DIV_ROUND_UP(MAX(ZMK_COMBOS_LEN, 1), 32)

uint8_t pressed_keys_count = 0;
// set of keys pressed
struct zmk_position_state_changed_event pressed_keys[MAX_COMBO_KEYS] = {};
// the set of candidate combos based on the currently pressed_keys
uint32_t candidates[BYTES_FOR_COMBOS_MASK];
// the last candidate that was completely pressed
int16_t fully_pressed_combo = INT16_MAX;
// a lookup dict that maps a key position to all combos on that position
uint32_t combo_lookup[ZMK_KEYMAP_LEN][BYTES_FOR_COMBOS_MASK] = {};
// combos that have been activated and still have (some) keys pressed
// this array is always contiguous from 0.
struct active_combo active_combos[CONFIG_ZMK_COMBO_MAX_PRESSED_COMBOS] = {};
uint8_t active_combo_count = 0;

struct k_work_delayable timeout_task;
int64_t timeout_task_timeout_at;

// this keeps track of the last non-combo, non-mod key tap
int64_t last_tapped_timestamp = INT32_MIN;
// this keeps track of the last time a combo was pressed
int64_t last_combo_timestamp = INT32_MIN;

static void store_last_tapped(int64_t timestamp) {
    if (timestamp > last_combo_timestamp) {
        last_tapped_timestamp = timestamp;
    }
}

// Store the combo key pointer in the combos array, one pointer for each key position
// The combos are sorted shortest-first, then by virtual-key-position.
static int initialize_combo(size_t index) {
    const struct combo_cfg *new_combo = &combos[index];

    for (size_t kp = 0; kp < new_combo->key_position_len; kp++) {
        if (new_combo->key_positions[kp] < ZMK_KEYMAP_LEN) {
            sys_bitfield_set_bit((mem_addr_t)&combo_lookup[new_combo->key_positions[kp]], index);
        }
    }

    return 0;
}

// Sorting by key count lets the bitmasks find the shortest combos first when matching.
static void rebuild(void) {
    k_mutex_lock(&slots_lock, K_FOREVER);
    combos_len = 0;
    for (int len = 1; len <= MAX_COMBO_KEYS; len++) {
        for (int s = 0; s < ZMK_COMBOS_LEN; s++) {
            const struct combo_slot *slot = &slots[s];
            if (!slot->used || slot->positions_count != len) {
                continue;
            }
            struct combo_cfg *c = &combos[combos_len++];
            *c = (struct combo_cfg){
                .key_position_len = len,
                .require_prior_idle_ms = slot->require_prior_idle_ms,
                .timeout_ms = slot->timeout_ms,
                .layer_mask = slot->layer_mask,
                .behavior = slot->behavior,
                .slow_release = slot->slow_release,
            };
            for (int k = 0; k < len; k++) {
                c->key_positions[k] = slot->positions[k];
            }
        }
    }
    k_mutex_unlock(&slots_lock);

    memset(combo_lookup, 0, sizeof(combo_lookup));
    for (int i = 0; i < combos_len; i++) {
        initialize_combo(i);
    }
    rebuild_pending = false;
    LOG_DBG("Have %d combos", combos_len);
}

// The engine's state refers to combos by their index in `combos`: rebuild only when idle.
static void rebuild_when_idle(void) {
    if (pressed_keys_count == 0 && active_combo_count == 0) {
        rebuild();
    } else {
        rebuild_pending = true;
    }
}

static bool combo_active_on_layer(const struct combo_cfg *combo, uint8_t layer) {
    if (!combo->layer_mask) {
        return true;
    }

    return combo->layer_mask & BIT(layer);
}

static bool is_quick_tap(const struct combo_cfg *combo, int64_t timestamp) {
    return (last_tapped_timestamp + combo->require_prior_idle_ms) > timestamp;
}

static int setup_candidates_for_first_keypress(int32_t position, int64_t timestamp) {
    int number_of_combo_candidates = 0;
    uint8_t highest_active_layer = zmk_keymap_highest_layer_active();

    for (size_t i = 0; i < combos_len; i++) {
        if (sys_bitfield_test_bit((mem_addr_t)&combo_lookup[position], i)) {
            const struct combo_cfg *combo = &combos[i];
            if (combo_active_on_layer(combo, highest_active_layer) &&
                !is_quick_tap(combo, timestamp)) {
                sys_bitfield_set_bit((mem_addr_t)&candidates, i);
                number_of_combo_candidates++;
            }
            // LOG_DBG("combo timeout %d %d %d", position, i, candidates[i].timeout_at);
        }
    }

    return number_of_combo_candidates;
}

static inline uint8_t zero_one_or_more_bits(uint32_t field) {
    if (field == 0) {
        return 0;
    }
    if ((field & (field - 1)) == 0) {
        return 1;
    }
    return 2;
}

static int filter_candidates(int32_t position) {
    int matches = 0;
    for (int i = 0; i < BYTES_FOR_COMBOS_MASK; i++) {
        candidates[i] &= combo_lookup[position][i];
        if (matches < 2) {
            matches += zero_one_or_more_bits(candidates[i]);
        }
    }

    LOG_DBG("combo matches after filter %d", matches);
    return matches;
}

static int64_t first_candidate_timeout() {
    if (pressed_keys_count == 0) {
        return LONG_MAX;
    }

    int64_t first_timeout = LONG_MAX;
    for (int i = 0; i < combos_len; i++) {
        if (sys_bitfield_test_bit((mem_addr_t)&candidates, i)) {
            first_timeout = MIN(first_timeout, combos[i].timeout_ms);
        }
    }

    return pressed_keys[0].data.timestamp + first_timeout;
}

static inline bool candidate_is_completely_pressed(const struct combo_cfg *candidate) {
    // this code assumes set(pressed_keys) <= set(candidate->key_positions)
    // this invariant is enforced by filter_candidates
    // since events may have been reraised after clearing one or more slots at
    // the start of pressed_keys (see: release_pressed_keys), we have to check
    // that each key needed to trigger the combo was pressed, not just the last.
    return candidate->key_position_len == pressed_keys_count;
}

static int cleanup();

static int filter_timed_out_candidates(int64_t timestamp) {
    __ASSERT(pressed_keys_count > 0, "Searching for a candidate timeout with no keys pressed");

    int remaining_candidates = 0;
    for (int i = 0; i < combos_len; i++) {
        if (sys_bitfield_test_bit((mem_addr_t)&candidates, i)) {

            if (pressed_keys[0].data.timestamp + combos[i].timeout_ms > timestamp) {
                remaining_candidates++;
            } else {
                sys_bitfield_clear_bit((mem_addr_t)&candidates, i);
            }
        }
    }

    LOG_DBG(
        "after filtering out timed out combo candidates: remaining_candidates=%d timestamp=%lld",
        remaining_candidates, timestamp);

    return remaining_candidates;
}

static int capture_pressed_key(const struct zmk_position_state_changed *ev) {
    if (pressed_keys_count == MAX_COMBO_KEYS) {
        return ZMK_EV_EVENT_BUBBLE;
    }

    pressed_keys[pressed_keys_count++] = copy_raised_zmk_position_state_changed(ev);
    return ZMK_EV_EVENT_CAPTURED;
}

const struct zmk_listener zmk_listener_combo;

static int release_pressed_keys() {
    uint8_t count = pressed_keys_count;
    pressed_keys_count = 0;
    for (int i = 0; i < count; i++) {
        struct zmk_position_state_changed_event *ev = &pressed_keys[i];
        if (i == 0) {
            LOG_DBG("combo: releasing position event %d", ev->data.position);
            ZMK_EVENT_RELEASE(*ev);
        } else {
            // reprocess events (see tests/combo/fully-overlapping-combos-3 for why this is needed)
            LOG_DBG("combo: reraising position event %d", ev->data.position);
            ZMK_EVENT_RAISE(*ev);
        }
    }

    return count;
}

static inline int press_combo_behavior(int combo_idx, const struct combo_cfg *combo,
                                       int32_t timestamp) {
    struct zmk_behavior_binding_event event = {
        .position = ZMK_VIRTUAL_KEY_POSITION_COMBO(combo_idx),
        .timestamp = timestamp,
#if IS_ENABLED(CONFIG_ZMK_SPLIT)
        .source = ZMK_POSITION_STATE_CHANGE_SOURCE_LOCAL,
#endif
    };

    last_combo_timestamp = timestamp;

    return zmk_behavior_invoke_binding(&combo->behavior, event, true);
}

static inline int release_combo_behavior(int combo_idx, const struct combo_cfg *combo,
                                         int32_t timestamp) {
    struct zmk_behavior_binding_event event = {
        .position = ZMK_VIRTUAL_KEY_POSITION_COMBO(combo_idx),
        .timestamp = timestamp,
#if IS_ENABLED(CONFIG_ZMK_SPLIT)
        .source = ZMK_POSITION_STATE_CHANGE_SOURCE_LOCAL,
#endif
    };

    return zmk_behavior_invoke_binding(&combo->behavior, event, false);
}

static void move_pressed_keys_to_active_combo(struct active_combo *active_combo) {

    int combo_length = MIN(pressed_keys_count, combos[active_combo->combo_idx].key_position_len);
    for (int i = 0; i < combo_length; i++) {
        active_combo->key_positions_pressed[i] = pressed_keys[i];
    }
    active_combo->key_positions_pressed_count = combo_length;

    // move any other pressed keys up
    for (int i = 0; i + combo_length < pressed_keys_count; i++) {
        pressed_keys[i] = pressed_keys[i + combo_length];
    }

    pressed_keys_count -= combo_length;
}

static struct active_combo *store_active_combo(int32_t combo_idx) {
    for (int i = 0; i < CONFIG_ZMK_COMBO_MAX_PRESSED_COMBOS; i++) {
        if (active_combos[i].combo_idx == UINT16_MAX) {
            active_combos[i].combo_idx = combo_idx;
            active_combo_count++;
            return &active_combos[i];
        }
    }
    LOG_ERR("Unable to store combo; already %d active. Increase "
            "CONFIG_ZMK_COMBO_MAX_PRESSED_COMBOS",
            CONFIG_ZMK_COMBO_MAX_PRESSED_COMBOS);
    return NULL;
}

static void activate_combo(int combo_idx) {
    struct active_combo *active_combo = store_active_combo(combo_idx);
    if (active_combo == NULL) {
        // unable to store combo
        release_pressed_keys();
        return;
    }
    move_pressed_keys_to_active_combo(active_combo);
    press_combo_behavior(combo_idx, &combos[combo_idx],
                         active_combo->key_positions_pressed[0].data.timestamp);
}

static void deactivate_combo(int active_combo_index) {
    active_combo_count--;
    if (active_combo_index != active_combo_count) {
        memcpy(&active_combos[active_combo_index], &active_combos[active_combo_count],
               sizeof(struct active_combo));
    }
    active_combos[active_combo_count] = (struct active_combo){0};
    active_combos[active_combo_count].combo_idx = UINT16_MAX;
}

/* returns true if a key was released. */
static bool release_combo_key(int32_t position, int64_t timestamp) {
    for (int combo_idx = 0; combo_idx < active_combo_count; combo_idx++) {
        struct active_combo *active_combo = &active_combos[combo_idx];

        bool key_released = false;
        bool all_keys_pressed = active_combo->key_positions_pressed_count ==
                                combos[active_combo->combo_idx].key_position_len;
        bool all_keys_released = true;
        for (int i = 0; i < active_combo->key_positions_pressed_count; i++) {
            if (key_released) {
                active_combo->key_positions_pressed[i - 1] = active_combo->key_positions_pressed[i];
                all_keys_released = false;
            } else if (active_combo->key_positions_pressed[i].data.position != position) {
                all_keys_released = false;
            } else { // position matches
                key_released = true;
            }
        }

        if (key_released) {
            active_combo->key_positions_pressed_count--;
            const struct combo_cfg *c = &combos[active_combo->combo_idx];
            if ((c->slow_release && all_keys_released) || (!c->slow_release && all_keys_pressed)) {
                release_combo_behavior(active_combo->combo_idx, c, timestamp);
            }
            if (all_keys_released) {
                deactivate_combo(combo_idx);
            }
            return true;
        }
    }
    return false;
}

static int cleanup() {
    k_work_cancel_delayable(&timeout_task);
    memset(candidates, 0, BYTES_FOR_COMBOS_MASK * sizeof(uint32_t));
    if (fully_pressed_combo != INT16_MAX) {
        activate_combo(fully_pressed_combo);
        fully_pressed_combo = INT16_MAX;
    }
    return release_pressed_keys();
}

static void update_timeout_task() {
    int64_t first_timeout = first_candidate_timeout();
    if (timeout_task_timeout_at == first_timeout) {
        return;
    }
    if (first_timeout == LLONG_MAX) {
        timeout_task_timeout_at = 0;
        k_work_cancel_delayable(&timeout_task);
        return;
    }
    if (k_work_reschedule(&timeout_task, K_MSEC(first_timeout - k_uptime_get())) >= 0) {
        timeout_task_timeout_at = first_timeout;
    }
}

static int position_state_down(const zmk_event_t *ev, struct zmk_position_state_changed *data) {
    int num_candidates;
    if (data->position >= ZMK_KEYMAP_LEN) {
        return ZMK_EV_EVENT_BUBBLE;
    }
    if (!pressed_keys_count) {
        num_candidates = setup_candidates_for_first_keypress(data->position, data->timestamp);
        if (num_candidates == 0) {
            return ZMK_EV_EVENT_BUBBLE;
        }
    } else {
        filter_timed_out_candidates(data->timestamp);
        num_candidates = filter_candidates(data->position);
    }

    LOG_DBG("combo: capturing position event %d", data->position);
    int ret = capture_pressed_key(data);
    update_timeout_task();

    if (num_candidates) {
        for (int i = 0; i < combos_len; i++) {
            if (sys_bitfield_test_bit((mem_addr_t)&candidates, i)) {
                const struct combo_cfg *candidate_combo = &combos[i];
                if (candidate_is_completely_pressed(candidate_combo)) {
                    fully_pressed_combo = i;
                    if (num_candidates == 1) {
                        cleanup();
                    }
                }

                return ret;
            }
        }
    } else {
        cleanup();
        return ret;
    }

    return -EINVAL;
}

static int position_state_up(const zmk_event_t *ev, struct zmk_position_state_changed *data) {
    int released_keys = cleanup();
    if (release_combo_key(data->position, data->timestamp)) {
        return ZMK_EV_EVENT_HANDLED;
    }
    if (released_keys > 1) {
        // The second and further key down events are re-raised. To preserve
        // correct order for e.g. hold-taps, reraise the key up event too.
        struct zmk_position_state_changed_event dupe_ev =
            copy_raised_zmk_position_state_changed(data);
        ZMK_EVENT_RAISE(dupe_ev);
        return ZMK_EV_EVENT_CAPTURED;
    }
    return ZMK_EV_EVENT_BUBBLE;
}

static void combo_timeout_handler(struct k_work *item) {
    if (timeout_task_timeout_at == 0 || k_uptime_get() < timeout_task_timeout_at) {
        // timer was cancelled or rescheduled.
        return;
    }
    if (filter_timed_out_candidates(timeout_task_timeout_at) == 0) {
        LOG_DBG("CLEANUP!");
        cleanup();
    }

    LOG_DBG("ABOUT TO UPDATE IN TIMEOUT");
    update_timeout_task();
    if (rebuild_pending) {
        rebuild_when_idle();
    }
}

static int position_state_changed_listener(const zmk_event_t *ev) {
    struct zmk_position_state_changed *data = as_zmk_position_state_changed(ev);
    if (data == NULL) {
        return ZMK_EV_EVENT_BUBBLE;
    }

    int ret;
    if (data->state) { // keydown
        ret = position_state_down(ev, data);
    } else { // keyup
        ret = position_state_up(ev, data);
    }
    if (rebuild_pending) {
        rebuild_when_idle();
    }
    return ret;
}

static int keycode_state_changed_listener(const zmk_event_t *eh) {
    struct zmk_keycode_state_changed *ev = as_zmk_keycode_state_changed(eh);
    if (ev->state && !is_mod(ev->usage_page, ev->keycode)) {
        store_last_tapped(ev->timestamp);
    }
    return ZMK_EV_EVENT_BUBBLE;
}

int behavior_combo_listener(const zmk_event_t *eh) {
    if (as_zmk_position_state_changed(eh) != NULL) {
        return position_state_changed_listener(eh);
    } else if (as_zmk_keycode_state_changed(eh) != NULL) {
        return keycode_state_changed_listener(eh);
    }
    return ZMK_EV_EVENT_BUBBLE;
}

ZMK_LISTENER(combo, behavior_combo_listener);
ZMK_SUBSCRIPTION(combo, zmk_position_state_changed);
ZMK_SUBSCRIPTION(combo, zmk_keycode_state_changed);

static void reset_slot(int s) {
    k_mutex_lock(&slots_lock, K_FOREVER);
    if (s < DT_SLOTS_LEN) {
        slots[s] = dt_slots[s];
    } else {
        slots[s] = (struct combo_slot){0};
    }
    k_mutex_unlock(&slots_lock);
}

static int combo_init(void) {
    for (size_t i = 0; i < CONFIG_ZMK_COMBO_MAX_PRESSED_COMBOS; i++) {
        active_combos[i].combo_idx = UINT16_MAX;
    }

    k_work_init_delayable(&timeout_task, combo_timeout_handler);
    for (int s = 0; s < ZMK_COMBOS_LEN; s++) {
        reset_slot(s);
    }
    rebuild();
    return 0;
}

SYS_INIT(combo_init, APPLICATION, CONFIG_KERNEL_INIT_PRIORITY_DEFAULT);

#if IS_ENABLED(CONFIG_ZMK_COMBO_RUNTIME)

// --- Runtime changes (management app) ---

#define SETTINGS_PREFIX "combo"
#define SAVED_VERSION 1

// What "combo/<slot>" holds: an unused slot (a devicetree combo that was removed) or a combo.
struct saved_combo {
    uint8_t version;
    uint8_t used;
    char name[ZMK_COMBO_NAME_LEN];
    uint8_t positions_count;
    uint8_t positions[ZMK_COMBO_MAX_KEYS];
    uint8_t slow_release;
    int32_t timeout_ms;
    int32_t require_prior_idle_ms;
    uint32_t layer_mask;
    zmk_behavior_local_id_t behavior;
    uint32_t param1;
    uint32_t param2;
} __packed;

static bool same_binding(const struct zmk_behavior_binding *a,
                         const struct zmk_behavior_binding *b) {
    if (!a->behavior_dev || !b->behavior_dev) {
        return a->behavior_dev == b->behavior_dev;
    }
    return strcmp(a->behavior_dev, b->behavior_dev) == 0 && a->param1 == b->param1 &&
           a->param2 == b->param2;
}

static bool same_slot(const struct combo_slot *a, const struct combo_slot *b) {
    if (a->used != b->used) {
        return false;
    }
    if (!a->used) {
        return true;
    }
    return a->positions_count == b->positions_count &&
           memcmp(a->positions, b->positions, a->positions_count) == 0 &&
           a->slow_release == b->slow_release && a->timeout_ms == b->timeout_ms &&
           a->require_prior_idle_ms == b->require_prior_idle_ms &&
           a->layer_mask == b->layer_mask && same_binding(&a->behavior, &b->behavior) &&
           strncmp(a->name, b->name, sizeof(a->name)) == 0;
}

static bool slot_is_default(int s) {
    static const struct combo_slot unused = {0};
    return same_slot(&slots[s], s < DT_SLOTS_LEN ? &dt_slots[s] : &unused);
}

bool zmk_combo_get(uint8_t s, struct zmk_combo_config *cfg) {
    if (s >= ZMK_COMBOS_LEN || !slots[s].used) {
        return false;
    }
    const struct combo_slot *slot = &slots[s];
    *cfg = (struct zmk_combo_config){
        .positions_count = slot->positions_count,
        .timeout_ms = slot->timeout_ms,
        .require_prior_idle_ms = slot->require_prior_idle_ms,
        .layer_mask = slot->layer_mask,
        .slow_release = slot->slow_release,
    };
    memcpy(cfg->positions, slot->positions, slot->positions_count);
    strlcpy(cfg->name, slot->name, sizeof(cfg->name));
    zmk_bcfg_binding_from(&cfg->binding, &slot->behavior);
    return true;
}

static int to_slot(struct combo_slot *out, const struct zmk_combo_config *cfg) {
    if (cfg->positions_count < 2 || cfg->positions_count > ZMK_COMBO_MAX_KEYS ||
        cfg->timeout_ms <= 0 || cfg->timeout_ms > UINT16_MAX ||
        cfg->require_prior_idle_ms < -1 || cfg->require_prior_idle_ms > INT16_MAX) {
        return -EINVAL;
    }
    if (ZMK_KEYMAP_LAYERS_LEN < 32 && (cfg->layer_mask >> ZMK_KEYMAP_LAYERS_LEN) != 0) {
        return -EINVAL;
    }
    for (int i = 0; i < cfg->positions_count; i++) {
        if (cfg->positions[i] >= ZMK_KEYMAP_LEN) {
            return -EINVAL;
        }
        for (int j = 0; j < i; j++) {
            if (cfg->positions[i] == cfg->positions[j]) {
                return -EINVAL;
            }
        }
    }

    *out = (struct combo_slot){
        .used = true,
        .positions_count = cfg->positions_count,
        .timeout_ms = cfg->timeout_ms,
        .require_prior_idle_ms = cfg->require_prior_idle_ms,
        .layer_mask = cfg->layer_mask,
        .slow_release = cfg->slow_release,
    };
    memcpy(out->positions, cfg->positions, cfg->positions_count);
    strlcpy(out->name, cfg->name, sizeof(out->name));

    int ret = zmk_bcfg_binding_to(&out->behavior, &cfg->binding);
    if (ret < 0) {
        return ret;
    }
    return zmk_behavior_validate_binding(&out->behavior) < 0 ? -EINVAL : 0;
}

struct slot_change {
    int slot;
    const struct combo_slot *value;
};

static int apply_slot(void *arg) {
    const struct slot_change *c = arg;
    k_mutex_lock(&slots_lock, K_FOREVER);
    slots[c->slot] = *c->value;
    k_mutex_unlock(&slots_lock);
    rebuild_when_idle();
    return 0;
}

static int rebuild_on_work_queue(void *arg) {
    rebuild_when_idle();
    return 0;
}

int zmk_combo_set(uint8_t s, const struct zmk_combo_config *cfg) {
    static struct combo_slot value;
    if (s >= ZMK_COMBOS_LEN) {
        return -ENOSPC;
    }
    int ret = to_slot(&value, cfg);
    if (ret < 0) {
        return ret;
    }
    value.dirty = true;
    struct slot_change c = {.slot = s, .value = &value};
    return zmk_bcfg_on_work_queue(apply_slot, &c);
}

int zmk_combo_remove(uint8_t s) {
    static const struct combo_slot removed = {.used = false, .dirty = true};
    if (s >= ZMK_COMBOS_LEN) {
        return -ENOSPC;
    }
    struct slot_change c = {.slot = s, .value = &removed};
    return zmk_bcfg_on_work_queue(apply_slot, &c);
}

bool zmk_combos_use_behavior(zmk_behavior_local_id_t id) {
    const char *name = zmk_behavior_find_behavior_name_from_local_id(id);
    if (!name) {
        return false;
    }
    for (int s = 0; s < ZMK_COMBOS_LEN; s++) {
        if (slots[s].used && slots[s].behavior.behavior_dev &&
            strcmp(slots[s].behavior.behavior_dev, name) == 0) {
            return true;
        }
    }
    return false;
}

static int load_cb(const char *key, size_t len, settings_read_cb read_cb, void *cb_arg,
                   void *param) {
    static struct saved_combo saved;
    static struct zmk_combo_config cfg;
    static struct combo_slot value;

    if (!key) {
        return 0;
    }
    char *end;
    unsigned long s = strtoul(key, &end, 10);
    if (end == key || *end != '\0' || s >= ZMK_COMBOS_LEN) {
        return 0;
    }
    if (len != sizeof(saved) || read_cb(cb_arg, &saved, sizeof(saved)) != sizeof(saved) ||
        saved.version != SAVED_VERSION) {
        LOG_WRN("Saved combo %lu is from another firmware, ignored", s);
        return 0;
    }

    if (!saved.used) {
        k_mutex_lock(&slots_lock, K_FOREVER);
        slots[s] = (struct combo_slot){0};
        k_mutex_unlock(&slots_lock);
        return 0;
    }

    cfg = (struct zmk_combo_config){
        .positions_count = saved.positions_count,
        .timeout_ms = saved.timeout_ms,
        .require_prior_idle_ms = saved.require_prior_idle_ms,
        .layer_mask = saved.layer_mask,
        .slow_release = saved.slow_release,
        .binding = {.behavior = saved.behavior, .param1 = saved.param1, .param2 = saved.param2},
    };
    memcpy(cfg.positions, saved.positions, sizeof(cfg.positions));
    memcpy(cfg.name, saved.name, sizeof(cfg.name));
    cfg.name[sizeof(cfg.name) - 1] = '\0';
    if (to_slot(&value, &cfg) < 0) {
        LOG_WRN("Saved combo %lu is invalid, ignored", s);
        return 0;
    }
    k_mutex_lock(&slots_lock, K_FOREVER);
    slots[s] = value;
    k_mutex_unlock(&slots_lock);
    return 0;
}

static int load_exact_cb(const char *key, size_t len, settings_read_cb read_cb, void *cb_arg,
                         void *param) {
    // Called with the key relative to "combo/<slot>" (NULL for an exact match): pass the slot.
    char slot_key[8];
    snprintf(slot_key, sizeof(slot_key), "%d", *(int *)param);
    return load_cb(slot_key, len, read_cb, cb_arg, NULL);
}

static void reload_slot(int s) {
    char key[16];
    snprintf(key, sizeof(key), SETTINGS_PREFIX "/%d", s);
    reset_slot(s);
    settings_load_subtree_direct(key, load_exact_cb, &s);
}

bool zmk_combos_unsaved(void) {
    for (int s = 0; s < ZMK_COMBOS_LEN; s++) {
        if (slots[s].dirty) {
            return true;
        }
    }
    return zmk_conditional_layers_unsaved();
}

int zmk_combos_save(void) {
    static struct saved_combo saved;
    char key[16];

    for (int s = 0; s < ZMK_COMBOS_LEN; s++) {
        struct combo_slot *slot = &slots[s];
        if (!slot->dirty) {
            continue;
        }
        snprintf(key, sizeof(key), SETTINGS_PREFIX "/%d", s);

        int ret;
        if (slot_is_default(s)) {
            ret = settings_delete(key);
        } else {
            struct zmk_bcfg_binding b = {0};
            if (slot->used) {
                zmk_bcfg_binding_from(&b, &slot->behavior);
            }
            saved = (struct saved_combo){
                .version = SAVED_VERSION,
                .used = slot->used,
                .positions_count = slot->positions_count,
                .slow_release = slot->slow_release,
                .timeout_ms = slot->timeout_ms,
                .require_prior_idle_ms = slot->require_prior_idle_ms,
                .layer_mask = slot->layer_mask,
                .behavior = b.behavior,
                .param1 = b.param1,
                .param2 = b.param2,
            };
            memcpy(saved.positions, slot->positions, sizeof(saved.positions));
            memcpy(saved.name, slot->name, sizeof(saved.name));
            ret = settings_save_one(key, &saved, sizeof(saved));
        }
        if (ret < 0) {
            LOG_ERR("Failed to save combo %d (%d)", s, ret);
            return ret;
        }
        slot->dirty = false;
    }
    return zmk_conditional_layers_save();
}

int zmk_combos_discard(void) {
    for (int s = 0; s < ZMK_COMBOS_LEN; s++) {
        if (slots[s].dirty) {
            reload_slot(s);
        }
    }
    zmk_bcfg_on_work_queue(rebuild_on_work_queue, NULL);
    return zmk_conditional_layers_discard();
}

int zmk_combos_reset_settings(void) {
    char key[16];
    for (int s = 0; s < ZMK_COMBOS_LEN; s++) {
        snprintf(key, sizeof(key), SETTINGS_PREFIX "/%d", s);
        settings_delete(key);
        reset_slot(s);
    }
    zmk_bcfg_on_work_queue(rebuild_on_work_queue, NULL);
    return zmk_conditional_layers_reset_settings();
}

static int combo_handle_set(const char *name, size_t len, settings_read_cb read_cb, void *cb_arg) {
    // Applied in the commit handler: the binding is saved by local id, and the local id table
    // may load after these entries.
    return 0;
}

static void rebuild_work_handler(struct k_work *work) { rebuild_when_idle(); }

static K_WORK_DEFINE(rebuild_work, rebuild_work_handler);

static int combo_handle_commit(void) {
    // Runs inside settings_load(), which holds the settings lock: read here, and rebuild on the
    // work queue without waiting for it (work there may be waiting for the settings lock).
    settings_load_subtree_direct(SETTINGS_PREFIX, load_cb, NULL);
    k_work_submit(&rebuild_work);
    return 0;
}

SETTINGS_STATIC_HANDLER_DEFINE(combo, SETTINGS_PREFIX, NULL, combo_handle_set, combo_handle_commit,
                               NULL);

#endif // IS_ENABLED(CONFIG_ZMK_COMBO_RUNTIME)

#endif
