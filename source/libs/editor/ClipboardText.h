#ifndef CLIPBOARDTEXT_H
#define CLIPBOARDTEXT_H

#include <nlohmann/json.hpp>
#include <objects/Object.h>
#include <optional>
#include <string>
#include <string_view>

// What the editor puts on the system clipboard: {"ecs3d": "<kind>", "version": 1, "content": ...}.
namespace clipboardText {
  // Copying JSON recurses once per level, so deeper text is refused. An object tree takes two levels per generation.
  inline constexpr int maxNesting = 2 * (static_cast<int>(maxObjectDepth) + 1) + 16;

  // nullopt when the content cannot be written as JSON, such as a string that is not UTF-8.
  [[nodiscard]] std::optional<std::string> write(std::string_view kind, const nlohmann::json& content);

  // Either the content, or a sentence saying why the text was refused.
  struct Parsed {
    std::optional<nlohmann::json> content;
    std::string error;
  };

  [[nodiscard]] Parsed parse(std::string_view text, std::string_view kind);
}

#endif //CLIPBOARDTEXT_H
