#include "ColliderSharedEditors.h"
#include "AssetSlot.h"
#include "../GuiComponents.h"
#include "../MixedFields.h"
#include "../PhysicsMaterialUse.h"
#include <objects/components/collisions/Collider.h>
#include <objects/components/collisions/ConvexMeshCollider.h>
#include <objects/components/collisions/StaticMeshCollider.h>
#include <glm/vec3.hpp>
#include <imgui.h>
#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <string>

namespace {
  // A one-line summary of which layers a mask includes, for the "Collides With" button face.
  std::string maskSummary(const uint32_t mask)
  {
    if (mask == 0xFFFFFFFFu)
    {
      return "All layers";
    }
    if (mask == 0u)
    {
      return "Nothing";
    }

    std::string summary;
    int listed = 0;
    for (int i = 0; i < 32; ++i)
    {
      if ((mask & (1u << i)) == 0u)
      {
        continue;
      }

      if (listed == 6)
      {
        summary += ", ...";
        break;
      }

      if (!summary.empty())
      {
        summary += ", ";
      }
      summary += std::to_string(i);
      ++listed;
    }

    return summary;
  }

  bool layerRow(Collider& collider, const MixedFields& mixed)
  {
    bool edited = false;

    // This collider's own layer: a drag field flanked by -/+ steppers.
    int layer = static_cast<int>(collider.getLayer());
    bool layerEdited = false;
    const bool layerMixed = mixed.contains("layer");

    gc::rowLabel("Layer");
    ImGui::PushID("ColliderLayer");
    const float step = ImGui::GetFrameHeight();
    const float spacing = ImGui::GetStyle().ItemSpacing.x;
    const float dragWidth = ImGui::GetContentRegionAvail().x - 2.0f * (step + spacing);

    if (ImGui::Button("-", ImVec2(step, step)))
    {
      layerEdited = layer > 0 || layerMixed;
      layer = std::max(layer - 1, 0);
    }
    ImGui::SameLine();
    ImGui::SetNextItemWidth(dragWidth);
    ImGui::PushItemFlag(ImGuiItemFlags_MixedValue, layerMixed);
    if (ImGui::DragInt("##layer", &layer, 0.1f, 0, 31))
    {
      layerEdited = true;
    }
    ImGui::PopItemFlag();
    ImGui::SameLine();
    if (ImGui::Button("+", ImVec2(step, step)))
    {
      layerEdited = layer < 31 || layerMixed;
      layer = std::min(layer + 1, 31);
    }
    ImGui::PopID();

    if (layerEdited)
    {
      collider.setLayer(static_cast<uint32_t>(std::clamp(layer, 0, 31)));
      edited = mixed.edited("layer");
    }

    return edited;
  }

  // The checklist behind the "Collides With" button. True when it changed the mask.
  bool maskPopup(uint32_t& mask)
  {
    bool maskEdited = false;

    if (ImGui::BeginPopup("maskPopup"))
    {
      if (ImGui::SmallButton("All"))
      {
        mask = 0xFFFFFFFFu;
        maskEdited = true;
      }
      ImGui::SameLine();
      if (ImGui::SmallButton("None"))
      {
        mask = 0u;
        maskEdited = true;
      }

      ImGui::Separator();

      // 32 layers is tall; keep the list in a fixed, scrollable box.
      ImGui::BeginChild("maskLayers", ImVec2(150.0f, 200.0f), false);
      for (int i = 0; i < 32; ++i)
      {
        bool on = (mask & (1u << i)) != 0u;
        char label[16];
        std::snprintf(label, sizeof(label), "Layer %d", i);
        if (ImGui::Checkbox(label, &on))
        {
          mask = on ? (mask | (1u << i)) : (mask & ~(1u << i));
          maskEdited = true;
        }
      }
      ImGui::EndChild();

      ImGui::EndPopup();
    }

    return maskEdited;
  }

  bool maskRow(Collider& collider, const MixedFields& mixed)
  {
    bool edited = false;

    // Which layers this collider collides with, as a checklist popup (bit N = layer N). The button is
    // custom-drawn text rather than a stock widget ImGuiItemFlags_MixedValue can format, so a disagreeing
    // mask shows "Mixed" on the button face directly instead.
    uint32_t mask = collider.getMask();
    const bool maskMixed = mixed.contains("mask");

    gc::rowLabel("Collides With");
    ImGui::PushID("ColliderMask");
    if (ImGui::Button(maskMixed ? "Mixed" : maskSummary(mask).c_str(),
                      ImVec2(ImGui::GetContentRegionAvail().x, 0.0f)))
    {
      ImGui::OpenPopup("maskPopup");
    }

    const bool maskEdited = maskPopup(mask);
    ImGui::PopID();

    if (maskEdited)
    {
      collider.setMask(mask);
      edited = mixed.edited("mask");
    }

    return edited;
  }

  bool bouncinessRow(const std::shared_ptr<Collider>& collider, const MixedFields& mixed)
  {
    bool edited = false;

    float bounciness = collider->getBounciness();
    if (gc::accentSlider("Bounciness", &bounciness, 0.0f, 1.0f, mixed.contains("bounciness")))
    {
      collider->setBounciness(bounciness);
      edited = mixed.edited("bounciness");
    }

    if (ImGui::IsItemHovered())
    {
      ImGui::SetTooltip("How much of its approach speed a contact keeps. Two colliders use the larger of theirs.\n"
                        "0 does not bounce off static geometry; 1 returns to the height it fell from.");
    }

    return edited;
  }
}

bool colliderLayerMaskEditor(const std::shared_ptr<Collider>& collider, const MixedFields& mixed)
{
  bool edited = layerRow(*collider, mixed);
  edited |= maskRow(*collider, mixed);

  return edited;
}

bool colliderSurfaceEditor(const std::shared_ptr<Collider>& collider, const SlotSources& sources,
                           const MixedFields& mixed)
{
  bool edited = false;

  if (const auto chosen = drawPhysicsMaterialSlot(sources.cache, sources.registry, collider->getMaterial(),
                                                  mixed.contains("material")))
  {
    collider->setMaterial(*chosen);
    edited = mixed.edited("material");
  }

  const bool replaced = !mixed.contains("material") &&
                        physicsMaterialUse::applies(sources.registry, collider->getMaterial());

  ImGui::BeginDisabled(replaced);
  edited |= bouncinessRow(collider, mixed);
  ImGui::EndDisabled();

  if (replaced && ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
  {
    ImGui::SetTooltip("The material's friction and bounciness replace this and the body's friction.");
  }

  return edited;
}

bool colliderRenderGizmoEditor(const std::shared_ptr<Collider>& collider, const MixedFields& mixed)
{
  bool renderCollider = collider->getRenderCollider();
  if (gc::accentCheckbox("Render Collider", &renderCollider, mixed.contains("renderCollider")))
  {
    collider->setRenderCollider(renderCollider);
    return mixed.edited("renderCollider");
  }

  return false;
}

template <typename Shape>
bool meshOffsetEditor(Shape& collider, const char* idLabel, const MixedFields& mixed)
{
  bool edited = false;

  glm::vec3 position = collider.getLocalPosition();
  glm::vec3 rotation = collider.getLocalRotation();
  glm::vec3 scale = collider.getLocalScale();

  ImGui::PushID(idLabel);
  if (gc::xyzGuiBoxed("Position", &position.x, &position.y, &position.z, 0.1f, mixed.contains("position")))
  {
    collider.setPosition(position);
    edited = mixed.edited("position");
  }

  if (gc::xyzGuiBoxed("Rotation", &rotation.x, &rotation.y, &rotation.z, 0.1f, mixed.contains("rotation")))
  {
    collider.setRotation(rotation);
    edited = mixed.edited("rotation");
  }

  if (gc::xyzGuiBoxed("Scale", &scale.x, &scale.y, &scale.z, 0.1f, mixed.contains("scale")))
  {
    collider.setScale(scale);
    edited = mixed.edited("scale");
  }
  ImGui::PopID();

  return edited;
}

template bool meshOffsetEditor(ConvexMeshCollider&, const char*, const MixedFields&);
template bool meshOffsetEditor(StaticMeshCollider&, const char*, const MixedFields&);
