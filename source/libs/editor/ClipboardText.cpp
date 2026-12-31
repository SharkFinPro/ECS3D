#include "ClipboardText.h"
#include <EditBroadcast.h>
#include <cstddef>
#include <utility>

namespace {
  constexpr int currentVersion = 1;

  clipboardText::Parsed refused(std::string error)
  {
    return { std::nullopt, std::move(error) };
  }

  // The position of the quote that ends the string opened at `open`, or past the end without one.
  std::size_t closingQuote(const std::string_view text, const std::size_t open)
  {
    std::size_t i = open + 1;
    for (; i < text.size() && text[i] != '"'; ++i)
    {
      if (text[i] == '\\')
      {
        ++i;
      }
    }

    return i;
  }

  // Scanned rather than given to the parser as a callback, which makes parsing many siblings quadratic.
  bool nestsTooDeeply(const std::string_view text)
  {
    int depth = 0;
    for (std::size_t i = 0; i < text.size(); ++i)
    {
      const char c = text[i];
      if (c == '"')
      {
        i = closingQuote(text, i);
      }
      else if (c == '{' || c == '[')
      {
        if (++depth > clipboardText::maxNesting)
        {
          return true;
        }
      }
      else if (c == '}' || c == ']')
      {
        --depth;
      }
    }

    return false;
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

    // Checked before anything copies the content.
    if (nestsTooDeeply(text))
    {
      return refused("The clipboard holds data nested too deeply.");
    }

    // Discarded when the text is not JSON.
    return openEnvelope(nlohmann::json::parse(text, nullptr, false), kind);
  }
}
