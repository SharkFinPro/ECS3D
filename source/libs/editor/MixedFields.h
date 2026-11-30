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
// choices must leave every one of them out.
class MixedFields {
public:
  MixedFields() = default;
  explicit MixedFields(std::unordered_set<std::string> keys, std::vector<uuids::uuid> selected = {})
    : m_keys(std::move(keys)), m_selected(std::move(selected)) {}

  [[nodiscard]] bool contains(const std::string& key) const { return m_keys.contains(key); }

  [[nodiscard]] const std::vector<uuids::uuid>& selected() const { return m_selected; }

private:
  std::unordered_set<std::string> m_keys;
  std::vector<uuids::uuid> m_selected;
};

#endif //MIXEDFIELDS_H
