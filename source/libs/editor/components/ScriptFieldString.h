#ifndef SCRIPTFIELDSTRING_H
#define SCRIPTFIELDSTRING_H

#include <nlohmann/json.hpp>
#include <imgui.h>
#include <cstddef>
#include <string>

// What the user did to a string field this frame. reverted is Escape undoing what was typed.
enum class ScriptStringEdit { none, typed, reverted };

namespace scriptFieldString {
  struct Input {
    std::string* text = nullptr;
    bool edited = false;
  };

  inline int onEdit(ImGuiInputTextCallbackData* data)
  {
    auto* input = static_cast<Input*>(data->UserData);
    if (data->EventFlag == ImGuiInputTextFlags_CallbackResize)
    {
      input->text->resize(static_cast<std::size_t>(data->BufTextLen));
      data->Buf = input->text->data();
    }
    else if (data->EventFlag == ImGuiInputTextFlags_CallbackEdit)
    {
      input->edited = true;
    }

    return 0;
  }
}

// A string field's text box. `text` takes the new text when the result is not none.
inline ScriptStringEdit drawScriptFieldString(const char* label, const nlohmann::json& value, const bool mixed,
                                              std::string& text)
{
  // A mixed field is passed as empty even while focused: ImGui keeps what is typed, and passing the primary's
  // value on the frame after a click would read as the user clearing it.
  text = value.is_string() && !mixed ? value.get<std::string>() : std::string();

  // InputText's own result is also true whenever the passed text differs from the typed one, as it does every
  // frame a field stays mixed, so only its edit callback tells what the user did.
  scriptFieldString::Input input{ &text };
  ImGui::InputTextWithHint(label, mixed ? "(mixed)" : "", text.data(), text.capacity() + 1,
                           ImGuiInputTextFlags_CallbackResize | ImGuiInputTextFlags_CallbackEdit,
                           scriptFieldString::onEdit, &input);

  if (ImGui::IsItemDeactivatedAfterEdit() && ImGui::IsKeyPressed(ImGuiKey_Escape))
  {
    return ScriptStringEdit::reverted;
  }

  return input.edited ? ScriptStringEdit::typed : ScriptStringEdit::none;
}

#endif //SCRIPTFIELDSTRING_H
