/*
 * Copyright (c) 2021 The ZMK Contributors
 *
 * SPDX-License-Identifier: MIT
 */

#define DT_DRV_COMPAT zmk_conditional_layers

#include <stddef.h>
#include <stdint.h>
#include <string.h>
#include <zephyr/kernel.h>

#include <zephyr/devicetree.h>
#include <zephyr/logging/log.h>
#include <zephyr/settings/settings.h>

#include <zmk/combos.h>
#include <zmk/event_manager.h>
#include <zmk/keymap.h>
#include <zmk/events/layer_state_changed.h>

LOG_MODULE_DECLARE(zmk, CONFIG_ZMK_LOG_LEVEL);

#if DT_HAS_COMPAT_STATUS_OKAY(DT_DRV_COMPAT) || IS_ENABLED(CONFIG_ZMK_COMBO_RUNTIME)

static K_SEM_DEFINE(conditional_layer_sem, 1, 1);

// Conditional layer configuration that activates the specified then-layer when all if-layers are
// active. With two if-layers, this is referred to as "tri-layer", and is commonly used to activate
// a third "adjust" layer if and only if the "lower" and "raise" layers are both active.
struct conditional_layer_cfg {
    // A bitmask of each layer that must be pressed for this conditional layer config to activate.
    zmk_keymap_layers_state_t if_layers_state_mask;

    // The layer number that should be active while all layers in the if-layers mask are active.
    int8_t then_layer;
};

#define IF_LAYER_BIT(node_id, prop, idx) BIT(DT_PROP_BY_IDX(node_id, prop, idx)) |

// Evaluates to conditional_layer_cfg struct initializer.
#define CONDITIONAL_LAYER_DECL(n)                                                                  \
    {                                                                                              \
        .if_layers_state_mask = DT_FOREACH_PROP_ELEM(n, if_layers, IF_LAYER_BIT) 0,                \
        .then_layer = DT_PROP(n, then_layer),                                                      \
    },

// The devicetree's conditional layers.
static const struct conditional_layer_cfg DT_CONDITIONAL_LAYER_CFGS[] = {
#if DT_HAS_COMPAT_STATUS_OKAY(DT_DRV_COMPAT)
    DT_INST_FOREACH_CHILD(0, CONDITIONAL_LAYER_DECL)
#endif
};

#define DT_CFGS_LEN (sizeof(DT_CONDITIONAL_LAYER_CFGS) / sizeof(*DT_CONDITIONAL_LAYER_CFGS))

// Local change for the management app: the configurations in use, changeable at runtime.
static struct conditional_layer_cfg CONDITIONAL_LAYER_CFGS[ZMK_CONDITIONAL_LAYERS_LEN];
static int32_t NUM_CONDITIONAL_LAYER_CFGS;

// Ensures all layer updates are processed if one conditional layer activates another.
static bool conditional_layer_updates_needed;
// Tracks which layers have been locked by conditional layer activations.
static uint32_t layer_locked_by_conditional = 0;

static void conditional_layer_activate(int8_t layer, bool locking) {
    // This may trigger another event that could, in turn, activate additional then-layers. However,
    // the process will eventually terminate (at worst, when every layer is active).
    if (!zmk_keymap_layer_active(layer) || (locking && !zmk_keymap_layer_locked(layer))) {
        LOG_DBG("layer %d", layer);
        zmk_keymap_layer_activate(layer, locking);
    }
}

static void conditional_layer_deactivate(int8_t layer, bool locking) {
    // This may deactivate a then-layer that's already active via another mechanism (e.g., a
    // momentary layer behavior). However, the same problem arises when multiple keys with the same
    // &mo binding are held and then one is released, so it's probably not an issue in practice.
    if (zmk_keymap_layer_active(layer) && (!zmk_keymap_layer_locked(layer) || locking)) {
        LOG_DBG("layer %d", layer);
        zmk_keymap_layer_deactivate(layer, locking);
    }
}

static int layer_state_changed_listener(const zmk_event_t *ev) {
    conditional_layer_updates_needed = true;

    // Semaphore ensures we don't re-enter the loop in the middle of doing update, and
    // ensures that "waterfalling layer updates" are all processed to trigger subsequent
    // nested conditional layers properly.
    if (k_sem_take(&conditional_layer_sem, K_NO_WAIT) < 0) {
        return 0;
    }

    while (conditional_layer_updates_needed) {
        int8_t max_then_layer = -1;
        uint32_t then_layers = 0;
        uint32_t then_layer_state = 0;
        conditional_layer_updates_needed = false;

        // On layer state changes, examines each conditional layer config to determine if then-layer
        // in the config should activate based on the currently active set of if-layers.
        for (int i = 0; i < NUM_CONDITIONAL_LAYER_CFGS; i++) {
            const struct conditional_layer_cfg *cfg = CONDITIONAL_LAYER_CFGS + i;
            zmk_keymap_layers_state_t mask = cfg->if_layers_state_mask;
            WRITE_BIT(then_layers, cfg->then_layer, true);
            max_then_layer = MAX(max_then_layer, cfg->then_layer);

            // Activate then-layer if and only if all if-layers are already active. Note that we
            // reevaluate the current layer state for each config since activation of one layer can
            // also trigger activation of another.
            if ((zmk_keymap_layer_state() & mask) == mask) {
                WRITE_BIT(then_layer_state, cfg->then_layer, true);
            }
            // Same as above, but for the lock status
            if ((zmk_keymap_layer_locks() & mask) == mask) {
                WRITE_BIT(layer_locked_by_conditional, cfg->then_layer, true);
            }
        }

        for (uint8_t layer = 0; layer <= max_then_layer; layer++) {
            if ((BIT(layer) & then_layers) != 0U) {
                bool locking = (BIT(layer) & layer_locked_by_conditional) != 0U;
                if ((BIT(layer) & then_layer_state) != 0U) {
                    conditional_layer_activate(layer, locking);
                } else {
                    conditional_layer_deactivate(layer, locking);
                    WRITE_BIT(layer_locked_by_conditional, layer, false);
                }
            }
        }
    }

    k_sem_give(&conditional_layer_sem);
    return 0;
}

ZMK_LISTENER(conditional_layer, layer_state_changed_listener);
ZMK_SUBSCRIPTION(conditional_layer, zmk_layer_state_changed);

static void load_defaults(void) {
    memcpy(CONDITIONAL_LAYER_CFGS, DT_CONDITIONAL_LAYER_CFGS, sizeof(DT_CONDITIONAL_LAYER_CFGS));
    NUM_CONDITIONAL_LAYER_CFGS = DT_CFGS_LEN;
}

static int conditional_layer_init(void) {
    load_defaults();
    return 0;
}

SYS_INIT(conditional_layer_init, APPLICATION, CONFIG_KERNEL_INIT_PRIORITY_DEFAULT);

#if IS_ENABLED(CONFIG_ZMK_COMBO_RUNTIME)

// --- Runtime changes (management app) ---

#define SETTINGS_KEY "condl"
#define SAVED_VERSION 1

struct saved_rule {
    uint32_t if_layers_mask;
    uint8_t then_layer;
} __packed;

struct saved_rules {
    uint8_t version;
    uint8_t count;
    struct saved_rule rules[ZMK_CONDITIONAL_LAYERS_LEN];
} __packed;

static bool dirty;

int zmk_conditional_layers_get(struct zmk_conditional_layer_config *cfgs, size_t max) {
    int n = MIN(max, NUM_CONDITIONAL_LAYER_CFGS);
    for (int i = 0; i < n; i++) {
        cfgs[i] = (struct zmk_conditional_layer_config){
            .if_layers_mask = CONDITIONAL_LAYER_CFGS[i].if_layers_state_mask,
            .then_layer = CONDITIONAL_LAYER_CFGS[i].then_layer,
        };
    }
    return n;
}

static int validate(const struct zmk_conditional_layer_config *cfgs, size_t count) {
    if (count > ZMK_CONDITIONAL_LAYERS_LEN) {
        return -EINVAL;
    }
    for (int i = 0; i < count; i++) {
        uint32_t mask = cfgs[i].if_layers_mask;
        if (mask == 0 || cfgs[i].then_layer >= ZMK_KEYMAP_LAYERS_LEN ||
            (mask & BIT(cfgs[i].then_layer))) {
            return -EINVAL;
        }
        if (ZMK_KEYMAP_LAYERS_LEN < 32 && (mask >> ZMK_KEYMAP_LAYERS_LEN) != 0) {
            return -EINVAL;
        }
    }
    return 0;
}

struct rules_change {
    const struct zmk_conditional_layer_config *cfgs;
    size_t count;
};

// On the system work queue, where layer changes run.
static int apply(void *arg) {
    const struct rules_change *c = arg;

    // A then-layer no rule turns on any more goes off, if a rule had turned it on.
    uint32_t old_then = 0, new_then = 0;
    for (int i = 0; i < NUM_CONDITIONAL_LAYER_CFGS; i++) {
        WRITE_BIT(old_then, CONDITIONAL_LAYER_CFGS[i].then_layer, true);
    }
    for (int i = 0; i < c->count; i++) {
        WRITE_BIT(new_then, c->cfgs[i].then_layer, true);
    }

    for (int i = 0; i < c->count; i++) {
        CONDITIONAL_LAYER_CFGS[i] = (struct conditional_layer_cfg){
            .if_layers_state_mask = c->cfgs[i].if_layers_mask,
            .then_layer = c->cfgs[i].then_layer,
        };
    }
    NUM_CONDITIONAL_LAYER_CFGS = c->count;

    for (uint8_t layer = 0; layer < 32; layer++) {
        if ((old_then & BIT(layer)) && !(new_then & BIT(layer))) {
            bool locking = (layer_locked_by_conditional & BIT(layer)) != 0;
            conditional_layer_deactivate(layer, locking);
            WRITE_BIT(layer_locked_by_conditional, layer, false);
        }
    }
    // Evaluate the new rules against the layers that are on now.
    layer_state_changed_listener(NULL);
    return 0;
}

int zmk_conditional_layers_set(const struct zmk_conditional_layer_config *cfgs, size_t count) {
    int ret = validate(cfgs, count);
    if (ret < 0) {
        return ret;
    }
    struct rules_change c = {.cfgs = cfgs, .count = count};
    ret = zmk_bcfg_on_work_queue(apply, &c);
    if (ret == 0) {
        dirty = true;
    }
    return ret;
}

static bool is_default(void) {
    if (NUM_CONDITIONAL_LAYER_CFGS != DT_CFGS_LEN) {
        return false;
    }
    for (int i = 0; i < DT_CFGS_LEN; i++) {
        if (CONDITIONAL_LAYER_CFGS[i].if_layers_state_mask !=
                DT_CONDITIONAL_LAYER_CFGS[i].if_layers_state_mask ||
            CONDITIONAL_LAYER_CFGS[i].then_layer != DT_CONDITIONAL_LAYER_CFGS[i].then_layer) {
            return false;
        }
    }
    return true;
}

bool zmk_conditional_layers_unsaved(void) { return dirty; }

int zmk_conditional_layers_save(void) {
    static struct saved_rules saved;
    if (!dirty) {
        return 0;
    }

    int ret;
    if (is_default()) {
        ret = settings_delete(SETTINGS_KEY);
    } else {
        saved = (struct saved_rules){.version = SAVED_VERSION, .count = NUM_CONDITIONAL_LAYER_CFGS};
        for (int i = 0; i < NUM_CONDITIONAL_LAYER_CFGS; i++) {
            saved.rules[i] = (struct saved_rule){
                .if_layers_mask = CONDITIONAL_LAYER_CFGS[i].if_layers_state_mask,
                .then_layer = CONDITIONAL_LAYER_CFGS[i].then_layer,
            };
        }
        ret = settings_save_one(SETTINGS_KEY, &saved,
                                offsetof(struct saved_rules, rules) +
                                    saved.count * sizeof(struct saved_rule));
    }
    if (ret < 0) {
        LOG_ERR("Failed to save conditional layers (%d)", ret);
        return ret;
    }
    dirty = false;
    return 0;
}

static struct zmk_conditional_layer_config boot_rules[ZMK_CONDITIONAL_LAYERS_LEN];
static size_t boot_count;

static void boot_apply(struct k_work *work) {
    struct rules_change c = {.cfgs = boot_rules, .count = boot_count};
    apply(&c);
}

static K_WORK_DEFINE(boot_apply_work, boot_apply);

static int load_cb(const char *key, size_t len, settings_read_cb read_cb, void *cb_arg,
                   void *param) {
    static struct saved_rules saved;
    static struct zmk_conditional_layer_config cfgs[ZMK_CONDITIONAL_LAYERS_LEN];

    if (key) {
        return 0;
    }
    memset(&saved, 0, sizeof(saved));
    if (len < offsetof(struct saved_rules, rules) || len > sizeof(saved) ||
        read_cb(cb_arg, &saved, len) != len || saved.version != SAVED_VERSION ||
        len != offsetof(struct saved_rules, rules) + saved.count * sizeof(struct saved_rule)) {
        LOG_WRN("Saved conditional layers are from another firmware, ignored");
        return 0;
    }
    for (int i = 0; i < saved.count; i++) {
        cfgs[i] = (struct zmk_conditional_layer_config){
            .if_layers_mask = saved.rules[i].if_layers_mask,
            .then_layer = saved.rules[i].then_layer,
        };
    }
    if (validate(cfgs, saved.count) < 0) {
        LOG_WRN("Saved conditional layers are invalid, ignored");
        return 0;
    }
    if (param) {
        // Loading at boot (inside settings_load, which holds the settings lock): apply on the
        // work queue without waiting for it.
        memcpy(boot_rules, cfgs, saved.count * sizeof(cfgs[0]));
        boot_count = saved.count;
        k_work_submit(&boot_apply_work);
        return 0;
    }
    struct rules_change c = {.cfgs = cfgs, .count = saved.count};
    return zmk_bcfg_on_work_queue(apply, &c);
}

static void reload(void) {
    static struct zmk_conditional_layer_config defaults[MAX(DT_CFGS_LEN, 1)];
    int n = 0;
    for (; n < DT_CFGS_LEN; n++) {
        defaults[n] = (struct zmk_conditional_layer_config){
            .if_layers_mask = DT_CONDITIONAL_LAYER_CFGS[n].if_layers_state_mask,
            .then_layer = DT_CONDITIONAL_LAYER_CFGS[n].then_layer,
        };
    }
    struct rules_change c = {.cfgs = defaults, .count = n};
    zmk_bcfg_on_work_queue(apply, &c);
}

int zmk_conditional_layers_discard(void) {
    if (!dirty) {
        return 0;
    }
    reload();
    settings_load_subtree_direct(SETTINGS_KEY, load_cb, NULL);
    dirty = false;
    return 0;
}

int zmk_conditional_layers_reset_settings(void) {
    settings_delete(SETTINGS_KEY);
    reload();
    dirty = false;
    return 0;
}

static int condl_handle_set(const char *name, size_t len, settings_read_cb read_cb,
                            void *cb_arg) {
    if (name) {
        return 0;
    }
    return load_cb(NULL, len, read_cb, cb_arg, (void *)1);
}

SETTINGS_STATIC_HANDLER_DEFINE(conditional_layers, SETTINGS_KEY, NULL, condl_handle_set, NULL,
                               NULL);

#endif // IS_ENABLED(CONFIG_ZMK_COMBO_RUNTIME)

#endif
