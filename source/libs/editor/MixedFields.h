#ifndef MIXEDFIELDS_H
#define MIXEDFIELDS_H

#include <string>
#include <unordered_set>
#include <utility>
#include <vector>
#include <uuid.h>

// The serialize() top-level keys (see ComponentFieldDelta.h) that disagree across a multi-selection, so a
// GuiHandler can show a distinct mixed state on just the fields that actually differ instead of silently
// showing the primary object's value. Default-constructed (empty) for the single-selection path, where
// nothing is mixed. It also names the selected objects (empty for a single selection), for a handler whose
// choices must leave every one of them out, and collects the keys the user acted on this frame: a
// multi-selection copies those even when the primary object's value did not move.
class MixedFields {
public:
  MixedFields() = default;
  explicit MixedFields(std::unordered_set<std::string> keys, std::vector<uuids::uuid> selected = {})
    : m_keys(std::move(keys)), m_selected(std::move(selected)) {}

  [[nodiscard]] bool contains(const std::string& key) const { return m_keys.contains(key); }

  [[nodiscard]] const std::vector<uuids::uuid>& selected() const { return m_selected; }

  // Every widget that reports an edit passes its result through here or picked(), naming its field.
  bool edited(const std::string& key, const bool used = true) const
  {
    if (used)
    {
      m_named.push_back(key);
    }

    return used;
  }

  // For a value picked from a list, a slot or a slider, which may be the one the primary already holds: an
  // edit when the primary changed or the selection disagrees.
  bool picked(const std::string& key, const bool changed) const
  {
    return edited(key, changed || contains(key));
  }

  // The user took back what they typed into `key` (Escape): a multi-selection returns it to each object's own
  // value. Always an edit.
  bool reverted(const std::string& key) const
  {
    m_reverted.push_back(key);

    return true;
  }

  [[nodiscard]] const std::vector<std::string>& named() const { return m_named; }

  [[nodiscard]] const std::vector<std::string>& revertedKeys() const { return m_reverted; }

private:
  std::unordered_set<std::string> m_keys;
  std::vector<uuids::uuid> m_selected;
  mutable std::vector<std::string> m_named;
  mutable std::vector<std::string> m_reverted;
};

#endif //MIXEDFIELDS_H
