#include "AnimatorEditor.h"
#include "../ComponentEditor.h"
#include <objects/components/Component.h>
#include <imgui.h>
#include <memory>

void registerAnimatorEditor(ComponentEditor& componentEditor)
{
  componentEditor.registerHandler("Animator",
    [](const std::shared_ptr<Component>& component, const MixedFields&) -> bool {
    if (ComponentEditor::displayHeader(component))
    {
      ImGui::PushTextWrapPos(0.0f);
      ImGui::TextDisabled("Plays an animation clip. Its fields cannot be edited here yet.");
      ImGui::PopTextWrapPos();
    }

    return false;
  });
}
