#include "ClipboardText.h"
#include <EditBroadcast.h>
#include <utility>

namespace {
  constexpr int currentVersion = 1;

  clipboardText::Parsed refused(std::string error)
  {
    return { std::nullopt, std::move(error) };
  }

  // Discarded when the text is not JSON. The limit is checked while parsing, before anything copies the content.
  nlohmann::json parseBounded(const std::string_view text, bool& tooDeep)
  {
    const auto limitNesting = [&tooDeep](const int depth, const nlohmann::json::parse_event_t event, nlohmann::json&) {
      const bool opens = event == nlohmann::json::parse_event_t::object_start
                         || event == nlohmann::json::parse_event_t::array_start;
      tooDeep = tooDeep || (opens && depth >= clipboardText::maxNesting);
      return !tooDeep;
    };

    return nlohmann::json::parse(text, limitNesting, false);
  }

  bool isEnvelope(const nlohmann::json& data)
  {
    return data.is_object() && data.contains("ecs3d") && data["ecs3d"].is_string() && data.contains("version")
           && data["version"].is_number_integer();
  }

  clipboardText::Parsed openEnvelope(nlohmann::json data, const std::string_view kind)
  {
    const std::string foreign = "The clipboard does not hold something copied from the editor.";
    if (!isEnvelope(data))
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

  Parsed parse(const std::string_view text, const std::string_view kind)
  {
    if (text.empty())
    {
      return refused("The clipboard is empty.");
    }

    if (text.size() > replication::maxCreatedObjectBytes)
    {
      return refused("The clipboard holds more than 32 MiB.");
    }

    bool tooDeep = false;
    auto data = parseBounded(text, tooDeep);
    if (tooDeep)
    {
      return refused("The clipboard holds data nested too deeply.");
    }

    return openEnvelope(std::move(data), kind);
  }
}
