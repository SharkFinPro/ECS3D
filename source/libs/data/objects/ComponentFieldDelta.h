#ifndef COMPONENTFIELDDELTA_H
#define COMPONENTFIELDDELTA_H

#include <nlohmann/json.hpp>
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
  // ignored (serialize() always emits the same key set for a given component kind). An array of bools is reported per
  // element, as "<key>.<index>".
  [[nodiscard]] std::vector<std::string> changedTopLevelKeys(const nlohmann::json& before,
                                                              const nlohmann::json& after);

  // The top-level keys where any of `serializedForms` disagrees with the first entry - the fields the
  // multi-select view shows as mixed instead of silently picking one object's value. Empty or single-
  // element input is never mixed. A key whose value is a Script-shaped "fields" array (a list of json
  // objects each carrying a "name") is compared entry by entry instead of as one opaque blob, and a
  // disagreeing entry is reported as "<key>.<entryName>" (e.g. "fields.speed") rather than just "fields" -
  // otherwise one differing script field would read as the whole field list being mixed. An array of bools is compared
  // element by element too, as "<key>.<index>".
  [[nodiscard]] std::vector<std::string> mixedTopLevelKeys(
    const std::vector<nlohmann::json>& serializedForms);

  // `keys` plus, when any of them belongs to a group of fields that only make sense together, the rest of
  // that group present in `after`. A convex mesh collider's hull is one such group: vertices and indices
  // index into each other, and the source model describes them, so one must not cross without the others.
  [[nodiscard]] std::vector<std::string> withLinkedKeys(const std::vector<std::string>& keys,
                                                        const nlohmann::json& after);

  // The keys a multi-selection edit copies from the primary to the other objects: those the user acted on
  // (`namedKeys`, whether or not the primary moved), those that changed between `before` and `after`, and the keys
  // linked to either. A "maxDistance" that only read as the "minDistance" beside it is left out unless named.
  [[nodiscard]] std::vector<std::string> propagatedKeys(const std::vector<std::string>& namedKeys,
                                                        const nlohmann::json& before, const nlohmann::json& after);

  // A copy of the script field value `source` for a holder whose value is `own`, or nullptr. A null is a number that
  // is not finite, which one holder does not take from another: it keeps its own part there, or 0 where it has none.
  [[nodiscard]] nlohmann::json keepOwnParts(const nlohmann::json* own, const nlohmann::json& source);

  // `target` with each of `keys` updated from `after`, using `before` to tell which part of a key actually
  // changed. For most keys this is a whole-value replacement (a nested vec3, stored as an array, is
  // swapped in whole rather than merged element-by-element). A key whose `before`/`after` value is a
  // Script-shaped "fields" array is handled per entry instead: only the entries whose "value" differs
  // between `before` and `after` are copied into `target`'s own array (by matching "name"), and only when
  // `target` already has an entry of that name - every other entry in `target`'s array, and any entry
  // `target` doesn't have, is left exactly as it was. Keys outside `keys` (a target object's own differing
  // fields) are untouched either way, which is the point: this is how one field's edit is applied to every
  // other selected object without overwriting the rest of their state. A key "<key>.<entryName>" copies that one
  // entry of a named-entry array, changed or not.
  [[nodiscard]] nlohmann::json applyKeyDelta(const nlohmann::json& target, const nlohmann::json& before,
                                             const nlohmann::json& after, const std::vector<std::string>& keys);

  // One multi-selection gesture over one component kind, fed a frame at a time.
  class MultiEditGesture {
  public:
    // Every object's serialized state as the gesture began, the primary's first.
    explicit MultiEditGesture(std::vector<nlohmann::json> starts);

    // `namedKeys` are the ones the user acted on this frame; they stay propagated for the rest of the gesture.
    void advance(const std::vector<std::string>& namedKeys, const nlohmann::json& primaryNow);

    // Puts `key` back to where the gesture began on every object, the primary's included. Call after advance.
    void revert(const std::string& key);

    // The state the object at `index` takes this frame; the primary's (0) is needed only after a revert. It builds on
    // `current`, so fields the gesture never touched keep live values; a touched field the user did not act on (a side
    // effect) that the primary has put back returns to the object's start.
    [[nodiscard]] nlohmann::json stateFor(std::size_t index, const nlohmann::json& current) const;

  private:
    std::vector<nlohmann::json> m_starts;
    nlohmann::json m_primaryNow;
    std::vector<std::string> m_named;
    std::vector<std::string> m_keys;

    // Key and, for a named-entry array, the entry name (else empty).
    std::set<std::pair<std::string, std::string>> m_touched;

    void touch();
  };
}

#endif //COMPONENTFIELDDELTA_H
