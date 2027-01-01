#include "RigidBodyEditor.h"
#include "../ComponentEditor.h"
#include "../EditorTheme.h"
#include "../GuiComponents.h"
#include "../MixedFields.h"
#include "../PhysicsMaterialUse.h"
#include <objects/components/RigidBody.h>
#include <imgui.h>
#include <cstdint>
#include <memory>
#include <string>
#include <utility>

namespace {
  bool displayKinematic(RigidBody& rigidBody, const MixedFields& mixed)
  {
    bool edited = false;
    bool kinematic = rigidBody.isKinematic();

    if (gc::accentCheckbox("Kinematic", &kinematic, mixed.contains("kinematic")))
    {
      rigidBody.setKinematic(kinematic);
      edited = mixed.edited("kinematic");
    }

    if (ImGui::IsItemHovered())
    {
      ImGui::SetTooltip("Moved only by its velocities or by a script, never by forces or contacts. It pushes and\n"
                        "carries other bodies as if infinitely heavy, as for a moving platform or a door.");
    }

    return edited;
  }

  bool displayGravity(RigidBody& rigidBody, const MixedFields& mixed)
  {
    bool edited = false;
    bool doGravity = rigidBody.getDoGravity();
    float gravity = rigidBody.getGravity();

    if (gc::accentCheckbox("Do Gravity", &doGravity, mixed.contains("doGravity")))
    {
      rigidBody.setDoGravity(doGravity);
      edited = mixed.edited("doGravity");
    }

    if (gc::labeledDrag("Gravity", &gravity, 0.1f, mixed.contains("gravity")))
    {
      rigidBody.setGravity(gravity);
      edited = mixed.edited("gravity") || edited;
    }

    return edited;
  }

  void noteMaterialFriction(const Component& rigidBody, const AssetRegistry* registry)
  {
    const auto* owner = rigidBody.getOwner();

    if (owner && physicsMaterialUse::onOwnCollider(registry, *owner))
    {
      gc::textWrappedColored(theme::t2, "The collider's physics material replaces this friction at that collider.");
    }
  }

  bool displayFriction(RigidBody& rigidBody, const MixedFields& mixed, const AssetRegistry* registry)
  {
    bool edited = false;
    float friction = rigidBody.getFriction();

    if (gc::accentSlider("Friction", &friction, 0.0f, 1.0f, mixed.contains("friction")))
    {
      rigidBody.setFriction(friction);
      edited = mixed.edited("friction");
    }

    if (ImGui::IsItemHovered())
    {
      ImGui::SetTooltip("How much sliding a contact can stop: up to this times how hard the bodies press\n"
                        "together. Two bodies use the geometric mean of theirs; static geometry uses this\n"
                        "body's. 0 is frictionless.");
    }

    noteMaterialFriction(rigidBody, registry);

    return edited;
  }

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

  bool displayCenterOfMass(RigidBody& rigidBody, const MixedFields& mixed)
  {
    bool edited = false;
    glm::vec3 center = rigidBody.getCenterOfMass();

    if (gc::xyzGuiStacked("Center of Mass", &center.x, &center.y, &center.z, 0.01f, mixed.contains("centerOfMass")))
    {
      rigidBody.setCenterOfMass(center);
      edited = mixed.edited("centerOfMass");
    }

    if (ImGui::IsItemHovered())
    {
      ImGui::SetTooltip("Where the body's weight acts and what it turns about, as an offset in the object's own\n"
                        "space that turns and scales with it. A low center keeps a body upright.");
    }

    return edited;
  }

  // A label and an X, Y and Z checkbox for the bits of `axes`, each its own field "<key>.<index>" so a
  // multi-selection edit leaves the other axes alone. True when one was clicked.
  bool displayAxes(const char* label, std::uint8_t* axes, const char* key, const MixedFields& mixed,
                   const char* tooltip)
  {
    gc::rowLabel(label);
    if (ImGui::IsItemHovered())
    {
      ImGui::SetTooltip("%s", tooltip);
    }

    bool clicked = false;
    ImGui::PushID(label);
    for (const auto& [name, index] : { std::pair{ "X", 0 }, std::pair{ "Y", 1 }, std::pair{ "Z", 2 } })
    {
      const auto axis = static_cast<std::uint8_t>(1 << index);
      const auto field = std::string(key) + "." + std::to_string(index);
      bool locked = (*axes & axis) != 0;
      if (gc::accentCheckboxCompact(name, &locked, mixed.contains(field)))
      {
        *axes = static_cast<std::uint8_t>(locked ? *axes | axis : *axes & ~axis);
        clicked = mixed.edited(field);
      }
      ImGui::SameLine();
    }
    ImGui::NewLine();
    ImGui::PopID();

    return clicked;
  }

  bool displayLocks(RigidBody& rigidBody, const MixedFields& mixed)
  {
    std::uint8_t movement = rigidBody.getLockedMovement();
    std::uint8_t rotation = rigidBody.getLockedRotation();

    const bool movementClicked = displayAxes("Lock Movement", &movement, "lockedMovement", mixed,
      "Keeps the body from moving along the checked world axes, whatever pushes it. A script or\n"
      "the editor can still place it.");
    if (movementClicked)
    {
      rigidBody.setLockedMovement(movement);
    }

    const bool rotationClicked = displayAxes("Lock Rotation", &rotation, "lockedRotation", mixed,
      "Keeps physics from turning the body about the checked world axes. Lock X and Z for a\n"
      "character that never tips.");
    if (rotationClicked)
    {
      rigidBody.setLockedRotation(rotation);
    }

    return movementClicked || rotationClicked;
  }

  bool displayMass(RigidBody& rigidBody, const MixedFields& mixed)
  {
    bool edited = false;
    float mass = rigidBody.getMass();

    if (gc::labeledDrag("Mass", &mass, 0.1f, mixed.contains("mass")))
    {
      rigidBody.setMass(mass);
      edited = mixed.edited("mass");
    }

    if (ImGui::IsItemHovered())
    {
      ImGui::SetTooltip("How heavy the body is. When two bodies collide or push, the lighter one moves more,\n"
                        "and a script's force or impulse moves a heavier body less. Gravity and friction slow\n"
                        "every body alike, whatever its mass.");
    }

    return edited;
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
      edited = displayKinematic(*rigidBody, mixed);
      edited = displayFriction(*rigidBody, mixed, assetRegistry) || edited;

      // The rest mean nothing to a kinematic body.
      ImGui::BeginDisabled(rigidBody->isKinematic() && !mixed.contains("kinematic"));
      edited = displayGravity(*rigidBody, mixed) || edited;
      edited = displayDamping(*rigidBody, mixed) || edited;
      edited = displayLocks(*rigidBody, mixed) || edited;
      edited = displayCenterOfMass(*rigidBody, mixed) || edited;
      edited = displayMass(*rigidBody, mixed) || edited;
      ImGui::EndDisabled();
    }

    return edited;
  });
}
