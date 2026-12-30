#ifndef SCRIPTFIELDSTRING_H
#define SCRIPTFIELDSTRING_H

#include <nlohmann/json.hpp>
#include <imgui.h>
#include <cstddef>
#include <string>

namespace scriptFieldString {
  inline int growBuffer(ImGuiInputTextCallbackData* data)
  {
    if (data->EventFlag == ImGuiInputTextFlags_CallbackResize)
    {
      auto* text = static_cast<std::string*>(data->UserData);
      text->resize(static_cast<std::size_t>(data->BufTextLen));
      data->Buf = text->data();
    }

    return 0;
  }
}

// A string field's text box. Returns true, with the new text in `text`, when the user changed it.
inline bool drawScriptFieldString(const char* label, const nlohmann::json& value, const bool mixed,
                                  std::string& text)
{
  // A mixed field is passed as empty even while focused: ImGui keeps what is typed, and passing the primary's
  // value on the frame after a click would read as the user clearing it.
  text = value.is_string() && !mixed ? value.get<std::string>() : std::string();

  return ImGui::InputTextWithHint(label, mixed ? "(mixed)" : "", text.data(), text.capacity() + 1,
                                  ImGuiInputTextFlags_CallbackResize, scriptFieldString::growBuffer, &text);
}

#endif //SCRIPTFIELDSTRING_H
