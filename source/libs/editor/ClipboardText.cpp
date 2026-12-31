#include "ClipboardText.h"
#include <EditBroadcast.h>
#include <utility>

namespace {
  constexpr int currentVersion = 1;

  clipboardText::Read refused(std::string error)
  {
    return { std::nullopt, std::move(error) };
  }
}

namespace clipboardText {
  std::optional<std::string> write(const std::string_view kind, const nlohmann::json& content)
  {
    try
    {
      return nlohmann::json{ { "ecs3d", kind }, { "version", currentVersion }, { "content", content } }.dump();
    }
    catch (const nlohmann::json::exception&)
    {
      return std::nullopt;
    }
  }

  Read read(const std::string_view text, const std::string_view kind)
  {
    if (text.empty())
    {
      return refused("The clipboard is empty.");
    }

    if (text.size() > replication::maxCreatedObjectBytes)
    {
      return refused("The clipboard holds more than 32 MiB.");
    }

    const std::string foreign = "The clipboard does not hold something copied from the editor.";
    auto data = nlohmann::json::parse(text, nullptr, false);
    if (!data.is_object() || !data.contains("ecs3d") || !data["ecs3d"].is_string() || !data.contains("version")
        || !data["version"].is_number_integer())
    {
      return refused(foreign);
    }

    if (data["version"] > currentVersion)
    {
      return refused("The clipboard was copied from a newer version of the editor.");
    }

    if (data["ecs3d"].get<std::string>() != kind)
    {
      return refused("The clipboard holds a different kind of editor data.");
    }

    if (!data.contains("content") || data["content"].is_null())
    {
      return refused(foreign);
    }

    return { std::move(data["content"]), {} };
  }
}
