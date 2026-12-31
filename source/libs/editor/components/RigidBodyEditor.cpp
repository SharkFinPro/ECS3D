#include "RigidBodyEditor.h"
#include "../ComponentEditor.h"
#include "../GuiComponents.h"
#include "../MixedFields.h"
#include <objects/components/RigidBody.h>
#include <imgui.h>
#include <cstdint>
#include <memory>
#include <utility>

namespace {
  bool displayDamping(RigidBody& rigidBody, const MixedFields& mixed)
  {
    bool edited = false;
    float linearDamping = rigidBody.getLinearDamping();
    float angularDamping = rigidBody.getAngularDamping();

    if (gc::labeledDrag("Linear Damping", &linearDamping, 0.01f, mixed.contains("linearDamping")))
    {
      rigidBody.setLinearDamping(linearDamping);
      edited = mixed.edited("linearDamping");
    }

    if (ImGui::IsItemHovered())
    {
      ImGui::SetTooltip("How fast a moving body slows by itself: its velocity is scaled by e^(-damping) each\n"
                        "second. 0 keeps a body in flight at its speed.");
    }

    if (gc::labeledDrag("Angular Damping", &angularDamping, 0.01f, mixed.contains("angularDamping")))
    {
      rigidBody.setAngularDamping(angularDamping);
      edited = mixed.edited("angularDamping");
    }

    if (ImGui::IsItemHovered())
    {
      ImGui::SetTooltip("How fast spin dies away by itself: it is scaled by e^(-damping) each second.\n"
                        "0 keeps a free body spinning.");
    }

    return edited;
  }

  // A label and an X, Y and Z checkbox for the bits of `axes`. True when one was clicked.
  bool displayAxes(const char* label, std::uint8_t* axes, const bool mixed, const char* tooltip)
  {
    gc::rowLabel(label);
    if (ImGui::IsItemHovered())
    {
      ImGui::SetTooltip("%s", tooltip);
    }

    bool clicked = false;
    ImGui::PushID(label);
    for (const auto& [name, axis] : { std::pair{ "X", axisLock::x }, std::pair{ "Y", axisLock::y },
                                      std::pair{ "Z", axisLock::z } })
    {
      bool locked = (*axes & axis) != 0;
      if (gc::accentCheckboxCompact(name, &locked, mixed))
      {
        *axes = static_cast<std::uint8_t>(locked ? *axes | axis : *axes & ~axis);
        clicked = true;
      }
      ImGui::SameLine();
    }
    ImGui::NewLine();
    ImGui::PopID();

    return clicked;
  }

  bool displayLocks(RigidBody& rigidBody, const MixedFields& mixed)
  {
    bool edited = false;
    std::uint8_t movement = rigidBody.getLockedMovement();
    std::uint8_t rotation = rigidBody.getLockedRotation();

    if (displayAxes("Lock Movement", &movement, mixed.contains("lockedMovement"),
                    "Keeps the body from moving along the checked world axes, whatever pushes it. A script or\n"
                    "the editor can still place it."))
    {
      rigidBody.setLockedMovement(movement);
      edited = mixed.edited("lockedMovement");
    }

    if (displayAxes("Lock Rotation", &rotation, mixed.contains("lockedRotation"),
                    "Keeps physics from turning the body about the checked world axes. Lock X and Z for a\n"
                    "character that never tips."))
    {
      rigidBody.setLockedRotation(rotation);
      edited = mixed.edited("lockedRotation");
    }

    return edited;
  }
}

void registerRigidBodyEditor(ComponentEditor& componentEditor)
{
  // Keyed by the componentTypeToString display name (what ObjectGUIManager looks the handler up by).
  componentEditor.registerHandler("Rigid Body",
    [](const std::shared_ptr<Component>& component, const MixedFields& mixed) -> bool {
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

      edited |= displayDamping(*rigidBody, mixed);
      edited |= displayLocks(*rigidBody, mixed);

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
