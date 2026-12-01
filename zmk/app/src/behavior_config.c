/*
 * Copyright (c) 2026 The ZMK Contributors
 *
 * SPDX-License-Identifier: MIT
 */

// Local addition for the management app: runtime configuration of behavior instances, see
// zmk/behavior_config.h. Changes apply at once (on the system work queue, where behaviors run)
// and are saved under "bcfg/<local id>" on an explicit save, together with the keymap.

#include <zephyr/kernel.h>
#include <zephyr/settings/settings.h>
#include <zephyr/logging/log.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <drivers/behavior.h>
#include <zmk/behavior.h>
#include <zmk/behavior_config.h>
#include <zmk/combos.h>
#include <zmk/keymap.h>
#include <zmk/matrix.h>

LOG_MODULE_DECLARE(zmk, CONFIG_ZMK_LOG_LEVEL);

int zmk_bcfg_binding_from(struct zmk_bcfg_binding *out, const struct zmk_behavior_binding *in) {
    out->behavior = in->behavior_dev ? zmk_behavior_get_local_id(in->behavior_dev) : 0;
    out->param1 = in->param1;
    out->param2 = in->param2;
    return 0;
}

int zmk_bcfg_binding_to(struct zmk_behavior_binding *out, const struct zmk_bcfg_binding *in) {
    const char *name = zmk_behavior_find_behavior_name_from_local_id(in->behavior);
    if (!name) {
        return -ENOENT;
    }
    out->behavior_dev = name;
#if IS_ENABLED(CONFIG_ZMK_BEHAVIOR_LOCAL_IDS_IN_BINDINGS)
    out->local_id = in->behavior;
#endif
    out->param1 = in->param1;
    out->param2 = in->param2;
    return 0;
}

struct wq_call {
    struct k_work work;
    struct k_sem done;
    int (*fn)(void *arg);
    void *arg;
    int ret;
};

static void wq_call_handler(struct k_work *work) {
    struct wq_call *c = CONTAINER_OF(work, struct wq_call, work);
    c->ret = c->fn(c->arg);
    k_sem_give(&c->done);
}

int zmk_bcfg_on_work_queue(int (*fn)(void *arg), void *arg) {
    if (k_current_get() == k_work_queue_thread_get(&k_sys_work_q)) {
        return fn(arg);
    }

    struct wq_call c = {.fn = fn, .arg = arg};
    k_work_init(&c.work, wq_call_handler);
    k_sem_init(&c.done, 0, 1);
    k_work_submit(&c.work);
    k_sem_take(&c.done, K_FOREVER);
    return c.ret;
}

#if IS_ENABLED(CONFIG_ZMK_BEHAVIOR_CONFIG)

#define SETTINGS_PREFIX "bcfg"
#define SAVED_VERSION 1

#if DT_HAS_COMPAT_STATUS_OKAY(zmk_behavior_slots)
#define SLOT_DEV(node, prop, idx) DEVICE_DT_GET(DT_PHANDLE_BY_IDX(node, prop, idx)),
static const struct device *const slots[] = {
    DT_FOREACH_PROP_ELEM(DT_INST(0, zmk_behavior_slots), behaviors, SLOT_DEV)};
#else
static const struct device *const slots[] = {};
#endif

const struct zmk_bcfg_driver_api *zmk_behavior_config_api(const struct device *dev) {
    if (!dev) {
        return NULL;
    }
    const struct behavior_driver_api *api = (const struct behavior_driver_api *)dev->api;
    return api ? api->config : NULL;
}

struct zmk_bcfg_common *zmk_behavior_config_common(const struct device *dev) {
    return zmk_behavior_config_api(dev) ? (struct zmk_bcfg_common *)dev->data : NULL;
}

bool zmk_behavior_config_is_slot(const struct device *dev) {
    for (int i = 0; i < ARRAY_SIZE(slots); i++) {
        if (slots[i] == dev) {
            return true;
        }
    }
    return false;
}

#define FOREACH_CONFIGURABLE(var)                                                                  \
    STRUCT_SECTION_FOREACH(zmk_behavior_ref, _ref_##var)                                           \
    for (const struct device *var = _ref_##var->device; var && zmk_behavior_config_api(var);      \
         var = NULL)

static const struct device *device_from_id(zmk_behavior_local_id_t id) {
    const char *name = zmk_behavior_find_behavior_name_from_local_id(id);
    return name ? zmk_behavior_get_binding(name) : NULL;
}

// --- Applying on the system work queue ---

struct apply_work {
    const struct device *dev;
    const struct zmk_bcfg *cfg;
};

static int apply_fn(void *arg) {
    struct apply_work *a = arg;
    return zmk_behavior_config_api(a->dev)->set(a->dev, a->cfg);
}

static int apply(const struct device *dev, const struct zmk_bcfg *cfg) {
    struct apply_work a = {.dev = dev, .cfg = cfg};
    return zmk_bcfg_on_work_queue(apply_fn, &a);
}

int zmk_behavior_config_get(const struct device *dev, struct zmk_bcfg *cfg, bool defaults) {
    const struct zmk_bcfg_driver_api *api = zmk_behavior_config_api(dev);
    if (!api) {
        return -ENOTSUP;
    }
    memset(cfg, 0, sizeof(*cfg));
    return api->get(dev, cfg, defaults);
}

// --- Validation ---

static int nested_ids(const struct zmk_bcfg *c, zmk_behavior_local_id_t *out, int max) {
    int n = 0;
#define ADD(id)                                                                                    \
    do {                                                                                           \
        if (n < max) {                                                                             \
            out[n++] = (id);                                                                       \
        }                                                                                          \
    } while (0)

    switch (c->type) {
    case ZMK_BCFG_HOLD_TAP:
        ADD(c->hold_tap.hold);
        ADD(c->hold_tap.tap);
        break;
    case ZMK_BCFG_MOD_MORPH:
        ADD(c->mod_morph.normal.behavior);
        ADD(c->mod_morph.morph.behavior);
        break;
    case ZMK_BCFG_MACRO:
        for (int i = 0; i < c->macro.count; i++) {
            if (c->macro.steps[i].control == ZMK_BCFG_MACRO_BEHAVIOR) {
                ADD(c->macro.steps[i].binding.behavior);
            }
        }
        break;
    case ZMK_BCFG_TAP_DANCE:
        for (int i = 0; i < c->tap_dance.count; i++) {
            ADD(c->tap_dance.bindings[i].behavior);
        }
        break;
    case ZMK_BCFG_STICKY_KEY:
        ADD(c->sticky_key.behavior);
        break;
    default:
        break;
    }
#undef ADD
    return n;
}

static int validate_full_binding(const struct zmk_bcfg_binding *b) {
    struct zmk_behavior_binding binding;
    int ret = zmk_bcfg_binding_to(&binding, b);
    if (ret < 0) {
        return ret;
    }
    return zmk_behavior_validate_binding(&binding) < 0 ? -EINVAL : 0;
}

static int validate(const struct zmk_bcfg *c) {
    zmk_behavior_local_id_t ids[MAX(ZMK_BCFG_MAX_MACRO_STEPS, ZMK_BCFG_MAX_TAP_DANCE_BINDINGS)];
    int ret;

    switch (c->type) {
    case ZMK_BCFG_HOLD_TAP:
        // Positions beyond the keymap are allowed: devicetree lists may contain them (they never
        // match a key), and the app must be able to write such a config back unchanged.
        if (c->hold_tap.flavor > 3 || c->hold_tap.positions_count > ZMK_BCFG_MAX_POSITIONS) {
            return -EINVAL;
        }
        break;
    case ZMK_BCFG_MOD_MORPH:
        if ((ret = validate_full_binding(&c->mod_morph.normal)) < 0 ||
            (ret = validate_full_binding(&c->mod_morph.morph)) < 0) {
            return ret;
        }
        break;
    case ZMK_BCFG_MACRO:
        if (c->macro.count > ZMK_BCFG_MAX_MACRO_STEPS) {
            return -EINVAL;
        }
        for (int i = 0; i < c->macro.count; i++) {
            if (c->macro.steps[i].control >= ZMK_BCFG_MACRO_CONTROL_COUNT) {
                return -EINVAL;
            }
        }
        break;
    case ZMK_BCFG_TAP_DANCE:
        if (c->tap_dance.count < 1 || c->tap_dance.count > ZMK_BCFG_MAX_TAP_DANCE_BINDINGS) {
            return -EINVAL;
        }
        for (int i = 0; i < c->tap_dance.count; i++) {
            if ((ret = validate_full_binding(&c->tap_dance.bindings[i])) < 0) {
                return ret;
            }
        }
        break;
    case ZMK_BCFG_CAPS_WORD:
        if (c->caps_word.count > ZMK_BCFG_MAX_CONTINUATIONS) {
            return -EINVAL;
        }
        break;
    case ZMK_BCFG_KEY_REPEAT:
        if (c->key_repeat.count > ZMK_BCFG_MAX_USAGE_PAGES) {
            return -EINVAL;
        }
        break;
    case ZMK_BCFG_STICKY_KEY:
        break;
    default:
        return -EINVAL;
    }

    int n = nested_ids(c, ids, ARRAY_SIZE(ids));
    for (int i = 0; i < n; i++) {
        if (!zmk_behavior_find_behavior_name_from_local_id(ids[i])) {
            return -ENOENT;
        }
    }
    return 0;
}

// Would `start` (the new config of `target`) reach `target` through nested behaviors?
#define MAX_VISIT 256
static bool reaches(const struct device *target, const struct zmk_bcfg *start) {
    static const struct device *queue[MAX_VISIT];
    static struct zmk_bcfg scratch;
    zmk_behavior_local_id_t ids[MAX(ZMK_BCFG_MAX_MACRO_STEPS, ZMK_BCFG_MAX_TAP_DANCE_BINDINGS)];
    int head = 0, tail = 0;

    const struct zmk_bcfg *cur = start;
    while (true) {
        int n = nested_ids(cur, ids, ARRAY_SIZE(ids));
        for (int i = 0; i < n; i++) {
            const struct device *d = device_from_id(ids[i]);
            if (d == target) {
                return true;
            }
            if (!d || !zmk_behavior_config_api(d)) {
                continue;
            }
            bool seen = false;
            for (int j = 0; j < tail; j++) {
                seen |= queue[j] == d;
            }
            if (!seen) {
                if (tail == MAX_VISIT) {
                    return true; // too deep to check: refuse
                }
                queue[tail++] = d;
            }
        }
        if (head == tail) {
            return false;
        }
        zmk_behavior_config_get(queue[head++], &scratch, false);
        cur = &scratch;
    }
}

static bool binding_uses(const struct zmk_behavior_binding *b, const struct device *dev) {
    return b && b->behavior_dev && strcmp(b->behavior_dev, dev->name) == 0;
}

// Is `dev` bound in any layer, encoder, or nested in another configurable instance?
static bool is_referenced(const struct device *dev) {
    static struct zmk_bcfg scratch;
    zmk_behavior_local_id_t ids[MAX(ZMK_BCFG_MAX_MACRO_STEPS, ZMK_BCFG_MAX_TAP_DANCE_BINDINGS)];

    for (zmk_keymap_layer_id_t l = 0; l < ZMK_KEYMAP_LAYERS_LEN; l++) {
        for (int p = 0; p < ZMK_KEYMAP_LEN; p++) {
            if (binding_uses(zmk_keymap_get_layer_binding_at_idx(l, p), dev)) {
                return true;
            }
        }
        for (int s = 0; s < zmk_keymap_sensor_count(); s++) {
            if (binding_uses(zmk_keymap_get_sensor_binding(l, s), dev)) {
                return true;
            }
        }
    }

    zmk_behavior_local_id_t id = zmk_behavior_get_local_id(dev->name);
#if IS_ENABLED(CONFIG_ZMK_COMBO_RUNTIME)
    if (zmk_combos_use_behavior(id)) {
        return true;
    }
#endif
    FOREACH_CONFIGURABLE(other) {
        if (other == dev) {
            continue;
        }
        zmk_behavior_config_get(other, &scratch, false);
        int n = nested_ids(&scratch, ids, ARRAY_SIZE(ids));
        for (int i = 0; i < n; i++) {
            if (ids[i] == id) {
                return true;
            }
        }
    }
    return false;
}

int zmk_behavior_config_set(const struct device *dev, const struct zmk_bcfg *cfg, const char *name,
                            bool in_use) {
    static struct zmk_bcfg current;
    struct zmk_bcfg_common *common = zmk_behavior_config_common(dev);
    if (!common) {
        return -ENOTSUP;
    }

    zmk_behavior_config_get(dev, &current, false);
    if (cfg->type != current.type) {
        return -EINVAL;
    }

    int ret = validate(cfg);
    if (ret < 0) {
        return ret;
    }
    if (reaches(dev, cfg)) {
        return -ELOOP;
    }
    if (!in_use && !zmk_behavior_config_is_slot(dev)) {
        return -EINVAL;
    }
    if (!in_use && common->in_use && is_referenced(dev)) {
        return -EBUSY;
    }

    ret = apply(dev, cfg);
    if (ret < 0) {
        return ret;
    }

    strlcpy(common->name, name ? name : "", sizeof(common->name));
    common->in_use = in_use;
    common->dirty = true;
    return 0;
}

bool zmk_behavior_config_is_customized(const struct device *dev) {
    static struct zmk_bcfg a, b;
    struct zmk_bcfg_common *common = zmk_behavior_config_common(dev);
    if (!common) {
        return false;
    }
    if (common->name[0] || (zmk_behavior_config_is_slot(dev) && common->in_use)) {
        return true;
    }
    zmk_behavior_config_get(dev, &a, false);
    zmk_behavior_config_get(dev, &b, true);
    return memcmp(&a, &b, sizeof(a)) != 0;
}

// --- Settings ---

struct saved_header {
    uint8_t version;
    uint8_t type;
    uint8_t in_use;
    uint8_t reserved;
    char name[ZMK_BCFG_NAME_LEN];
} __packed;

static uint8_t blob[sizeof(struct saved_header) + sizeof(struct zmk_bcfg)];

static size_t payload_size(const struct zmk_bcfg *c) {
    switch (c->type) {
    case ZMK_BCFG_HOLD_TAP:
        return offsetof(struct zmk_bcfg, hold_tap.positions) + c->hold_tap.positions_count;
    case ZMK_BCFG_MACRO:
        return offsetof(struct zmk_bcfg, macro.steps) +
               c->macro.count * sizeof(struct zmk_bcfg_macro_step);
    case ZMK_BCFG_TAP_DANCE:
        return offsetof(struct zmk_bcfg, tap_dance.bindings) +
               c->tap_dance.count * sizeof(struct zmk_bcfg_binding);
    case ZMK_BCFG_CAPS_WORD:
        return offsetof(struct zmk_bcfg, caps_word.continuations) +
               c->caps_word.count * sizeof(uint32_t);
    default:
        return sizeof(struct zmk_bcfg);
    }
}

static void settings_key(const struct device *dev, char *key, size_t len) {
    snprintf(key, len, SETTINGS_PREFIX "/%04x", zmk_behavior_get_local_id(dev->name));
}

static void reset_to_defaults(const struct device *dev) {
    static struct zmk_bcfg defaults;
    struct zmk_bcfg_common *common = zmk_behavior_config_common(dev);

    zmk_behavior_config_get(dev, &defaults, true);
    apply(dev, &defaults);
    common->name[0] = '\0';
    common->in_use = !zmk_behavior_config_is_slot(dev);
    common->dirty = false;
}

static int load_cb(const char *key, size_t len, settings_read_cb read_cb, void *cb_arg,
                   void *param) {
    static struct zmk_bcfg cfg;
    const struct device *dev = param;

    if (!dev) {
        if (!key) {
            return 0;
        }
        dev = device_from_id((zmk_behavior_local_id_t)strtoul(key, NULL, 16));
    }
    struct zmk_bcfg_common *common = zmk_behavior_config_common(dev);
    if (!common) {
        LOG_WRN("Saved config for unknown behavior %s", key ? key : "");
        return 0;
    }

    if (len < sizeof(struct saved_header) || len > sizeof(blob)) {
        LOG_WRN("Saved config for %s has a wrong size %d", dev->name, len);
        return 0;
    }
    int ret = read_cb(cb_arg, blob, len);
    if (ret < 0) {
        return ret;
    }

    const struct saved_header *h = (const struct saved_header *)blob;
    zmk_behavior_config_get(dev, &cfg, true);
    if (h->version != SAVED_VERSION || h->type != cfg.type) {
        LOG_WRN("Saved config for %s is from another firmware, ignored", dev->name);
        return 0;
    }

    memset(&cfg, 0, sizeof(cfg));
    memcpy(&cfg, blob + sizeof(*h), len - sizeof(*h));
    if (payload_size(&cfg) != len - sizeof(*h) || validate(&cfg) < 0) {
        LOG_WRN("Saved config for %s is invalid, ignored", dev->name);
        return 0;
    }

    ret = apply(dev, &cfg);
    if (ret < 0) {
        LOG_WRN("Saved config for %s failed to apply (%d)", dev->name, ret);
        return 0;
    }
    memcpy(common->name, h->name, sizeof(common->name));
    common->name[sizeof(common->name) - 1] = '\0';
    common->in_use = h->in_use || !zmk_behavior_config_is_slot(dev);
    common->dirty = false;
    return 0;
}

bool zmk_behavior_config_unsaved(void) {
    FOREACH_CONFIGURABLE(dev) {
        if (zmk_behavior_config_common(dev)->dirty) {
            return true;
        }
    }
    return false;
}

int zmk_behavior_config_save(void) {
    static struct zmk_bcfg cfg;
    char key[16];

    FOREACH_CONFIGURABLE(dev) {
        struct zmk_bcfg_common *common = zmk_behavior_config_common(dev);
        if (!common->dirty) {
            continue;
        }
        settings_key(dev, key, sizeof(key));

        int ret;
        if (!zmk_behavior_config_is_customized(dev)) {
            ret = settings_delete(key);
        } else {
            zmk_behavior_config_get(dev, &cfg, false);
            struct saved_header *h = (struct saved_header *)blob;
            *h = (struct saved_header){
                .version = SAVED_VERSION, .type = cfg.type, .in_use = common->in_use};
            memcpy(h->name, common->name, sizeof(h->name));
            size_t len = payload_size(&cfg);
            memcpy(blob + sizeof(*h), &cfg, len);
            ret = settings_save_one(key, blob, sizeof(*h) + len);
        }
        if (ret < 0) {
            LOG_ERR("Failed to save config of %s (%d)", dev->name, ret);
            return ret;
        }
        common->dirty = false;
    }
    return 0;
}

int zmk_behavior_config_discard(void) {
    char key[16];

    FOREACH_CONFIGURABLE(dev) {
        if (!zmk_behavior_config_common(dev)->dirty) {
            continue;
        }
        reset_to_defaults(dev);
        settings_key(dev, key, sizeof(key));
        settings_load_subtree_direct(key, load_cb, (void *)dev);
    }
    return 0;
}

int zmk_behavior_config_reset_settings(void) {
    char key[16];

    FOREACH_CONFIGURABLE(dev) {
        settings_key(dev, key, sizeof(key));
        settings_delete(key);
        reset_to_defaults(dev);
    }
    return 0;
}

static int bcfg_handle_set(const char *name, size_t len, settings_read_cb read_cb, void *cb_arg) {
    // Applied in the commit handler: nested behaviors are saved by local id, and the local id
    // table may load after these entries.
    return 0;
}

static int bcfg_handle_commit(void) {
    settings_load_subtree_direct(SETTINGS_PREFIX, load_cb, NULL);
    return 0;
}

SETTINGS_STATIC_HANDLER_DEFINE(behavior_config, SETTINGS_PREFIX, NULL, bcfg_handle_set,
                               bcfg_handle_commit, NULL);

static int behavior_config_init(void) {
    FOREACH_CONFIGURABLE(dev) {
        zmk_behavior_config_common(dev)->in_use = !zmk_behavior_config_is_slot(dev);
    }
    return 0;
}

SYS_INIT(behavior_config_init, APPLICATION, CONFIG_APPLICATION_INIT_PRIORITY);

#endif // IS_ENABLED(CONFIG_ZMK_BEHAVIOR_CONFIG)
