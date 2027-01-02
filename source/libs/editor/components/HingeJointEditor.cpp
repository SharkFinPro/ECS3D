#include "HingeJointEditor.h"
#include "../ComponentEditor.h"
#include "../GuiComponents.h"
#include "../ObjectChoices.h"
#include "../MixedFields.h"
#include <objects/Object.h>
#include <objects/ObjectManager.h>
#include <objects/components/HingeJoint.h>
#include <glm/vec3.hpp>
#include <imgui.h>
#include <algorithm>
#include <memory>
#include <string>
#include <vector>

void registerHingeJointEditor(ComponentEditor& componentEditor)
{
  // Keyed by the componentTypeToString display name ("Hinge Joint") ObjectGUIManager looks the handler up by.
  componentEditor.registerHandler("Hinge Joint",
    [](const std::shared_ptr<Component>& component, const MixedFields& mixed) -> bool {
    const auto joint = std::dynamic_pointer_cast<HingeJoint>(component);
    if (!joint)
    {
      return false;
    }

    bool edited = false;

    if (ComponentEditor::displayHeader(component))
    {
      const Object* owner = joint->getOwner();
      const ObjectManager* manager = owner ? owner->getManager() : nullptr;
      const uuids::uuid ownerUUID = owner ? owner->getUUID() : uuids::uuid{};

      std::vector<uuids::uuid> selectedUUIDs = mixed.selected();
      if (selectedUUIDs.empty())
      {
        selectedUUIDs.push_back(ownerUUID);
      }

      const uuids::uuid connected = joint->getConnectedObject();
      const bool connectedMixed = mixed.contains("connectedObject");

      gc::rowLabel("Connected");
      ImGui::SetNextItemWidth(ImGui::GetContentRegionAvail().x);
      ImGui::PushItemFlag(ImGuiItemFlags_MixedValue, connectedMixed);
      const bool open = ImGui::BeginCombo("##ConnectedObject",
                                          objectChoices::labelFor(manager, ownerUUID, connected,
                                                                  objectChoices::worldLabel).c_str());
      ImGui::PopItemFlag();
      if (open)
      {
        const auto choices = objectChoices::buildChoices(manager, selectedUUIDs,
                                                          objectChoices::worldLabel);

        for (const auto& choice : choices)
        {
          ImGui::PushID(uuids::to_string(choice.uuid).c_str());
          const bool picked = ImGui::Selectable(choice.label.c_str(), choice.uuid == connected && !connectedMixed);
          ImGui::PopID();

          const bool chosen = picked && mixed.picked("connectedObject", choice.uuid != connected);
          if (chosen)
          {
            joint->setConnectedObject(choice.uuid);
          }
          edited |= chosen;
        }

        ImGui::EndCombo();
      }

      glm::vec3 anchor = joint->getAnchor();
      glm::vec3 axis = joint->getAxis();
      bool collideConnected = joint->getCollideConnected();
      float bearingDamping = joint->getBearingDamping();

      if (gc::xyzGuiBoxed("Anchor", &anchor.x, &anchor.y, &anchor.z, 0.01f, mixed.contains("anchor")))
      {
        joint->setAnchor(anchor);
        edited = mixed.edited("anchor");
      }

      // The component stores a normalized axis and ignores a zero one.
      if (gc::xyzGuiBoxed("Axis", &axis.x, &axis.y, &axis.z, 0.01f, mixed.contains("axis")))
      {
        joint->setAxis(axis);
        edited |= mixed.edited("axis", HingeJoint::acceptsAxis(axis));
      }

      if (gc::accentCheckbox("Collide Connected", &collideConnected, mixed.contains("collideConnected")))
      {
        joint->setCollideConnected(collideConnected);
        edited = mixed.edited("collideConnected");
      }

      if (gc::labeledDrag("Bearing Damping", &bearingDamping, 0.01f, mixed.contains("bearingDamping")))
      {
        joint->setBearingDamping(std::max(bearingDamping, 0.0f));
        edited = mixed.edited("bearingDamping");
      }

      if (ImGui::IsItemHovered())
      {
        ImGui::SetTooltip("Per second: how fast the bearing brakes the bodies' relative spin about the axis.");
      }

      bool limitsEnabled = joint->getLimitsEnabled();
      const bool limitsMixed = mixed.contains("limitsEnabled");
      if (gc::accentCheckbox("Limits", &limitsEnabled, limitsMixed))
      {
        joint->setLimitsEnabled(limitsEnabled);
        edited = mixed.edited("limitsEnabled");
      }

      if (limitsEnabled || limitsMixed)
      {
        float lowerLimit = joint->getLowerLimit();
        float upperLimit = joint->getUpperLimit();

        if (gc::labeledDrag("Lower Limit", &lowerLimit, 0.5f, mixed.contains("lowerLimit")))
        {
          joint->setLowerLimit(lowerLimit);
          edited = mixed.edited("lowerLimit");
        }

        if (ImGui::IsItemHovered())
        {
          ImGui::SetTooltip("Degrees from the pose the joint was first solved in (changing the anchor, axis or connected object resets it).");
        }

        if (gc::labeledDrag("Upper Limit", &upperLimit, 0.5f, mixed.contains("upperLimit")))
        {
          joint->setUpperLimit(upperLimit);
          edited = mixed.edited("upperLimit");
        }

        if (ImGui::IsItemHovered())
        {
          ImGui::SetTooltip("Degrees from the pose the joint was first solved in (changing the anchor, axis or connected object resets it).");
        }
      }
    }

    return edited;
  });
}
