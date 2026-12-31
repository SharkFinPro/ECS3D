#include "RigidBodyEditor.h"
#include "../ComponentEditor.h"
#include "../EditorTheme.h"
#include "../GuiComponents.h"
#include "../MixedFields.h"
#include "../PhysicsMaterialUse.h"
#include <objects/components/RigidBody.h>
#include <imgui.h>
#include <memory>

namespace {
  void noteMaterialFriction(const Component& rigidBody, const AssetRegistry* registry)
  {
    const auto* owner = rigidBody.getOwner();

    if (owner && physicsMaterialUse::onOwnCollider(registry, *owner))
    {
      gc::textWrappedColored(theme::t2, "The collider's physics material replaces this friction at that collider.");
    }
  }
}

void registerRigidBodyEditor(ComponentEditor& componentEditor, const AssetRegistry* assetRegistry)
{
  // Keyed by the componentTypeToString display name (what ObjectGUIManager looks the handler up by).
  componentEditor.registerHandler("Rigid Body",
    [assetRegistry](const std::shared_ptr<Component>& component, const MixedFields& mixed) -> bool {
    const auto rigidBody = std::dynamic_pointer_cast<RigidBody>(component);
    if (!rigidBody)
    {
      return false;
    }

    bool edited = false;

    if (ComponentEditor::displayHeader(component))
    {
      bool doGravity = rigidBody->getDoGravity();
      float gravity = rigidBody->getGravity();
      float friction = rigidBody->getFriction();
      float mass = rigidBody->getMass();

      if (gc::accentCheckbox("Do Gravity", &doGravity, mixed.contains("doGravity")))
      {
        rigidBody->setDoGravity(doGravity);
        edited = mixed.edited("doGravity");
      }

      if (gc::labeledDrag("Gravity", &gravity, 0.1f, mixed.contains("gravity")))
      {
        rigidBody->setGravity(gravity);
        edited = mixed.edited("gravity");
      }

      if (gc::accentSlider("Friction", &friction, 0.0f, 1.0f, mixed.contains("friction")))
      {
        rigidBody->setFriction(friction);
        edited = mixed.edited("friction");
      }

      if (ImGui::IsItemHovered())
      {
        ImGui::SetTooltip("How much sliding a contact can stop: up to this times how hard the bodies press\n"
                          "together. Two bodies use the geometric mean of theirs; static geometry uses this\n"
                          "body's. 0 is frictionless.");
      }

      noteMaterialFriction(*component, assetRegistry);

      if (gc::labeledDrag("Mass", &mass, 0.1f, mixed.contains("mass")))
      {
        rigidBody->setMass(mass);
        edited = mixed.edited("mass");
      }

      if (ImGui::IsItemHovered())
      {
        ImGui::SetTooltip("How heavy the body is. When two bodies collide or push, the lighter one moves more,\n"
                          "and a script's force or impulse moves a heavier body less. Gravity and friction slow\n"
                          "every body alike, whatever its mass.");
      }
    }

    return edited;
  });
}
