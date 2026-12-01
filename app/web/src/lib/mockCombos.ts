// Mock combos and layer rules (zmk.combos), as the keymap file defines them, with the firmware's
// checks: at least two different keys, valid layers, a rule never turns on one of its own layers.

import type { Combo, CombosRequest, CombosResponse, CombosResult, ConditionalLayer } from "./types";

const MAX_COMBOS = 32;
const MAX_KEYS = 8;
const MAX_RULES = 8;
const LAYERS = 8;
const KEYS = 64;

const defaults = (togId: number): { combos: Map<number, Combo>; rules: ConditionalLayer[] } => ({
  combos: new Map([
    [0, {
      slot: 0, name: "toggle_gaming", keyPositions: [59, 57], binding: { behaviorId: togId, param1: 3, param2: 0 },
      timeoutMs: 50, requirePriorIdleMs: -1, layers: 0, slowRelease: false,
    }],
  ]),
  rules: [{ ifLayers: 0b110, thenLayer: 4 }],
});

const copy = <T>(x: T): T => JSON.parse(JSON.stringify(x));

export function createMockCombos(togId: number, behaviorExists: (id: number) => boolean) {
  let saved = defaults(togId);
  let current = copy({ combos: [...saved.combos], rules: saved.rules });
  let combos = new Map<number, Combo>(current.combos);
  let rules = current.rules;

  const snapshot = () => JSON.stringify({ c: [...combos].sort((a, b) => a[0] - b[0]), r: rules });
  let savedSnapshot = snapshot();

  function validCombo(c: Combo): CombosResult {
    if (c.slot >= MAX_COMBOS) return "SET_ERR_NO_SLOT";
    const keys = c.keyPositions ?? [];
    if (keys.length < 2 || keys.length > MAX_KEYS || new Set(keys).size !== keys.length || keys.some((k) => k >= KEYS)) return "SET_ERR_INVALID";
    if (!(c.timeoutMs > 0) || (c.requirePriorIdleMs ?? -1) < -1 || (c.layers ?? 0) >>> LAYERS !== 0) return "SET_ERR_INVALID";
    if (!behaviorExists(c.binding?.behaviorId)) return "SET_ERR_UNKNOWN_BEHAVIOR";
    return "SET_OK";
  }

  function validRules(list: ConditionalLayer[]): CombosResult {
    if (list.length > MAX_RULES) return "SET_ERR_NO_SLOT";
    for (const r of list) {
      if (!r.ifLayers || r.thenLayer >= LAYERS || r.ifLayers & (1 << r.thenLayer) || r.ifLayers >>> LAYERS !== 0) return "SET_ERR_INVALID";
    }
    return "SET_OK";
  }

  return {
    get unsaved() {
      return snapshot() !== savedSnapshot;
    },
    save() {
      saved = { combos: new Map(copy([...combos])), rules: copy(rules) };
      savedSnapshot = snapshot();
    },
    discard() {
      combos = new Map(copy([...saved.combos]));
      rules = copy(saved.rules);
    },
    reset() {
      saved = defaults(togId);
      this.discard();
      savedSnapshot = snapshot();
    },
    /** Answers a combos request; `changed` is called after a successful change. */
    handle(req: CombosRequest, changed: () => void): CombosResponse {
      if (req.getInfo) {
        return {
          getInfo: {
            maxCombos: MAX_COMBOS, maxKeysPerCombo: MAX_KEYS, maxConditionalLayers: MAX_RULES,
            comboSlots: [...combos.keys()].sort((a, b) => a - b), conditionalLayers: copy(rules),
          },
        };
      }
      if (req.getCombo !== undefined) {
        return { getCombo: copy(combos.get(req.getCombo)) ?? ({ slot: req.getCombo, keyPositions: [] } as unknown as Combo) };
      }
      if (req.setCombo) {
        const code = validCombo(req.setCombo);
        if (code === "SET_OK") {
          combos.set(req.setCombo.slot, copy(req.setCombo));
          changed();
        }
        return { setCombo: code };
      }
      if (req.removeCombo !== undefined) {
        if (req.removeCombo >= MAX_COMBOS) return { removeCombo: "SET_ERR_NO_SLOT" };
        combos.delete(req.removeCombo);
        changed();
        return { removeCombo: "SET_OK" };
      }
      if (req.setConditionalLayers) {
        const list = req.setConditionalLayers.conditionalLayers ?? [];
        const code = validRules(list);
        if (code === "SET_OK") {
          rules = copy(list);
          changed();
        }
        return { setConditionalLayers: code };
      }
      throw new Error("The mock host does not know this combos request.");
    },
    /** Is a behavior bound by a combo (freeing its slot is refused)? */
    uses(behaviorId: number) {
      return [...combos.values()].some((c) => c.binding.behaviorId === behaviorId);
    },
  };
}
