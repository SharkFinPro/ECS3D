#include "ConstantMotionEditor.h"
#include "../ComponentEditor.h"
#include "../GuiComponents.h"
#include "../MixedFields.h"
#include <objects/ConstantMotionRunner.h>
#include <objects/components/ConstantMotion.h>
#include <glm/vec3.hpp>
#include <imgui.h>
#include <algorithm>
#include <memory>

namespace {
  const char* repeatLabel(const MotionRepeat repeat)
  {
    return repeat == MotionRepeat::backAndForth ? "Back and forth" : "Restart";
  }

  bool drawRepeat(ConstantMotion& motion, const MixedFields& mixed)
  {
    const bool repeatMixed = mixed.contains("repeat");
    bool edited = false;

    gc::rowLabel("Repeat");
    ImGui::SetNextItemWidth(ImGui::GetContentRegionAvail().x);
    ImGui::PushItemFlag(ImGuiItemFlags_MixedValue, repeatMixed);
    const bool open = ImGui::BeginCombo("##MotionRepeat", repeatLabel(motion.getRepeat()));
    ImGui::PopItemFlag();
    if (!open)
    {
      return false;
    }

    for (const MotionRepeat choice : { MotionRepeat::restart, MotionRepeat::backAndForth })
    {
      if (ImGui::Selectable(repeatLabel(choice), choice == motion.getRepeat() && !repeatMixed))
      {
        motion.setRepeat(choice);
        edited = mixed.edited("repeat");
      }
    }

    ImGui::EndCombo();

    return edited;
  }

  void drawIgnoredNote(const ConstantMotion& motion)
  {
    const auto* owner = motion.getOwner();
    if (!owner || !constantMotion::ignoredByRigidBody(*owner))
    {
      return;
    }

    ImGui::PushTextWrapPos(0.0f);
    ImGui::TextDisabled("Ignored: physics moves an object with a Rigid Body.");
    ImGui::PopTextWrapPos();
  }
}

void registerConstantMotionEditor(ComponentEditor& componentEditor)
{
  componentEditor.registerHandler("Constant Motion",
    [](const std::shared_ptr<Component>& component, const MixedFields& mixed) -> bool {
    const auto motion = std::dynamic_pointer_cast<ConstantMotion>(component);
    if (!motion || !ComponentEditor::displayHeader(component))
    {
      return false;
    }

    bool edited = false;
    drawIgnoredNote(*motion);

    glm::vec3 spin = motion->getSpin();
    if (gc::xyzGuiBoxed("Spin", &spin.x, &spin.y, &spin.z, 1.0f, mixed.contains("spin")))
    {
      motion->setSpin(spin);
      edited = mixed.edited("spin");
    }

    if (ImGui::IsItemHovered())
    {
      ImGui::SetTooltip("Degrees per second about the object's own axes.");
    }

    glm::vec3 velocity = motion->getVelocity();
    if (gc::xyzGuiBoxed("Velocity", &velocity.x, &velocity.y, &velocity.z, 0.1f, mixed.contains("velocity")))
    {
      motion->setVelocity(velocity);
      edited = mixed.edited("velocity");
    }

    float period = motion->getPeriod();
    if (gc::labeledDrag("Period", &period, 0.05f, mixed.contains("period")))
    {
      motion->setPeriod(std::max(period, 0.0f));
      edited = mixed.edited("period");
    }

    if (ImGui::IsItemHovered())
    {
      ImGui::SetTooltip("Seconds before the velocity's travel repeats. 0 never repeats.");
    }

    edited |= drawRepeat(*motion, mixed);

    return edited;
  });
}
