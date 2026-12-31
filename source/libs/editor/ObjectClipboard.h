#ifndef OBJECTCLIPBOARD_H
#define OBJECTCLIPBOARD_H

#include <nlohmann/json.hpp>
#include <uuid.h>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

class Object;
class ObjectManager;

// Copy, cut and paste of whole objects, over serialize() json.
namespace objectClipboard {
  inline constexpr std::string_view clipboardKind = "objects";

  // The named objects that are not inside another named one, in scene order.
  [[nodiscard]] std::vector<std::shared_ptr<Object>> topObjects(const ObjectManager& scene,
                                                                const std::vector<uuids::uuid>& objects);

  // nullopt when none of the objects exist, or they cannot be written as text a paste would accept.
  [[nodiscard]] std::optional<std::string> copyText(const ObjectManager& scene,
                                                    const std::vector<uuids::uuid>& objects);

  // Either the sceneEdit that adds the copies, or a sentence saying why the text was refused.
  struct Paste {
    std::optional<nlohmann::json> edit;
    std::string error;
  };

  // The copies take new uuids and become the last children of `parent` (null = scene root).
  [[nodiscard]] Paste pasteEdit(std::string_view text, const ObjectManager& scene,
                                const std::shared_ptr<Object>& parent);
}

#endif //OBJECTCLIPBOARD_H
