#include "AudioListenerEditor.h"
#include "../ComponentEditor.h"
#include "../GuiComponents.h"
#include "../MixedFields.h"
#include <objects/components/AudioListener.h>
#include <imgui.h>
#include <memory>

void registerAudioListenerEditor(ComponentEditor& componentEditor)
{
  componentEditor.registerHandler("Audio Listener",
    [](const std::shared_ptr<Component>& component, const MixedFields& mixed) -> bool {
    const auto listener = std::dynamic_pointer_cast<AudioListener>(component);
    if (!listener || !ComponentEditor::displayHeader(component))
    {
      return false;
    }

    bool edited = false;

    bool active = listener->isActive();
    if (gc::accentCheckbox("Active", &active, mixed.contains("active")))
    {
      edited = mixed.picked("active", active != listener->isActive());
      listener->setActive(active);
    }

    ImGui::PushTextWrapPos(0.0f);
    ImGui::TextDisabled("The scene is heard here.");
    ImGui::PopTextWrapPos();

    return edited;
  });
}
