#ifndef COMPONENTFIELDDELTA_H
#define COMPONENTFIELDDELTA_H

#include <nlohmann/json_fwd.hpp>
#include <cstddef>
#include <memory>
#include <set>
#include <string>
#include <utility>
#include <vector>

class Object;
class Component;

// Headless (no ImGui) logic backing the Inspector's multi-selection editing: which components are common
// to every selected object, which top-level serialize() fields disagree across them, and how to apply a
// single field's change to one component's own json without touching its other fields. Kept in ECS3DData
// so it can be exercised by the headless test suite, which cannot link the editor's ImGui/renderer code.
namespace componentFieldDelta {
  // Identifies a component "kind" independent of any one object: its type (a collider's subtype where it
  // has one, since Box and Sphere are edited by different widgets and must not be treated as the same
  // kind), plus a script's class name (several script classes can coexist under ComponentType::script, and
  // only same-class instances are the same kind across objects).
  [[nodiscard]] std::string componentSignature(const std::shared_ptr<Component>& component);

  // The component signatures present on every object in `objects`, in the order they first appear on
  // objects[0] (stable so the multi-select view lists them the same way every frame). Empty for an empty
  // `objects`.
  [[nodiscard]] std::vector<std::string> commonComponentSignatures(
    const std::vector<std::shared_ptr<Object>>& objects);

  // The union of every component signature present on any object in `objects` - commonComponentSignatures
  // is a subset of this; the difference is what the "N components not shared..." message counts.
  [[nodiscard]] std::vector<std::string> allComponentSignatures(
    const std::vector<std::shared_ptr<Object>>& objects);

  // The component on `object` matching `signature` (from getComponents() or getScripts()), or nullptr if
  // the object has none matching.
  [[nodiscard]] std::shared_ptr<Component> findComponentBySignature(const std::shared_ptr<Object>& object,
                                                                     const std::string& signature);

  // The top-level keys where `before` and `after` disagree (present in both, compared by value equality).
  // Exact equality is correct here - this detects whether the *stored* values are identical, not whether
  // two computed results are close, so there is no tolerance to apply. A key missing from either side is
  // ignored (serialize() always emits the same key set for a given component kind).
  [[nodiscard]] std::vector<std::string> changedTopLevelKeys(const nlohmann::json& before,
                                                              const nlohmann::json& after);

  // The top-level keys where any of `serializedForms` disagrees with the first entry - the fields the
  // multi-select view shows as mixed instead of silently picking one object's value. Empty or single-
  // element input is never mixed. A key whose value is a Script-shaped "fields" array (a list of json
  // objects each carrying a "name") is compared entry by entry instead of as one opaque blob, and a
  // disagreeing entry is reported as "<key>.<entryName>" (e.g. "fields.speed") rather than just "fields" -
  // otherwise one differing script field would read as the whole field list being mixed.
  [[nodiscard]] std::vector<std::string> mixedTopLevelKeys(
    const std::vector<nlohmann::json>& serializedForms);

  // `keys` plus, when any of them belongs to a group of fields that only make sense together, the rest of
  // that group present in `after`. A convex mesh collider's hull is one such group: vertices and indices
  // index into each other, and the source model describes them, so one must not cross without the others.
  [[nodiscard]] std::vector<std::string> withLinkedKeys(const std::vector<std::string>& keys,
                                                        const nlohmann::json& after);

  // The members of `mixedKeys` that belong to such a linked group. An edit that leaves the primary object as
  // it was (a drop of what it already holds) propagates these and nothing else.
  [[nodiscard]] std::vector<std::string> linkedMixedKeys(const std::vector<std::string>& mixedKeys);

  // The members of `mixedKeys` that an edit leaving the primary unchanged still applies to the whole selection:
  // the linked hull group, plus an asset slot's "effect" or "clip" (dropping or clearing to what the primary already
  // holds means "set the selection to this"). Any other mixed key is left alone.
  [[nodiscard]] std::vector<std::string> reassertedMixedKeys(const std::vector<std::string>& mixedKeys);

  // The keys a multi-selection edit copies from the primary to the other objects, given the primary's state when
  // the gesture began and now: what changed (else the reasserted mixed keys), plus linked keys. A "maxDistance"
  // that only read as the "minDistance" beside it is left out.
  [[nodiscard]] std::vector<std::string> propagatedKeys(const std::vector<std::string>& mixedKeys,
                                                        const nlohmann::json& before, const nlohmann::json& after);

  // `target` with each of `keys` updated from `after`, using `before` to tell which part of a key actually
  // changed. For most keys this is a whole-value replacement (a nested vec3, stored as an array, is
  // swapped in whole rather than merged element-by-element). A key whose `before`/`after` value is a
  // Script-shaped "fields" array is handled per entry instead: only the entries whose "value" differs
  // between `before` and `after` are copied into `target`'s own array (by matching "name"), and only when
  // `target` already has an entry of that name - every other entry in `target`'s array, and any entry
  // `target` doesn't have, is left exactly as it was. Keys outside `keys` (a target object's own differing
  // fields) are untouched either way, which is the point: this is how one field's edit is applied to every
  // other selected object without overwriting the rest of their state.
  [[nodiscard]] nlohmann::json applyKeyDelta(const nlohmann::json& target, const nlohmann::json& before,
                                             const nlohmann::json& after, const std::vector<std::string>& keys);

  // One multi-selection gesture over one component kind, fed a frame at a time.
  class MultiEditGesture {
  public:
    // Every object's serialized state as the gesture began, the primary's first.
    explicit MultiEditGesture(const std::vector<nlohmann::json>& starts);

    // `mixedKeys` is what the selection disagrees on; only the first frame's can reassert anything.
    void advance(const std::vector<std::string>& mixedKeys, const nlohmann::json& primaryNow);

    // The state the object at `index` (1 and up) takes this frame. It builds on `current`, so fields the gesture
    // never touched keep live values; touched fields the primary has put back return to the object's start.
    [[nodiscard]] nlohmann::json stateFor(std::size_t index, const nlohmann::json& current) const;

  private:
    std::vector<std::string> m_starts;
    std::string m_primaryNow;
    std::vector<std::string> m_reasserted;
    std::vector<std::string> m_keys;

    // Key and, for a named-entry array, the entry name (else empty).
    std::set<std::pair<std::string, std::string>> m_touched;

    bool m_started = false;

    void touch(const nlohmann::json& primaryBefore, const nlohmann::json& primaryNow);
  };
}

#endif //COMPONENTFIELDDELTA_H
