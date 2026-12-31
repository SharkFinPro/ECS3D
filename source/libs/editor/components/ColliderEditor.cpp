#include "ColliderEditor.h"
#include "AssetSlot.h"
#include "ConvexHullFromModel.h"
#include "../AssetDragDrop.h"
#include "../ComponentEditor.h"
#include "../GuiComponents.h"
#include "../MixedFields.h"
#include "../PhysicsMaterialUse.h"
#include "../TerrainReadout.h"
#include <GpuAssetCache.h>
#include <terrain/TerrainStore.h>
#include <objects/components/collisions/Collider.h>
#include <objects/components/collisions/BoxCollider.h>
#include <objects/components/collisions/CapsuleCollider.h>
#include <objects/components/collisions/ConvexMeshCollider.h>
#include <objects/components/collisions/CylinderCollider.h>
#include <objects/components/collisions/SphereCollider.h>
#include <objects/components/collisions/Terrain.h>
#include <uuid.h>
#include <glm/vec3.hpp>
#include <imgui.h>
#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <utility>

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

  // Layer index (0-31) + collision mask rows, shared by every collider shape since the fields live on the
  // Collider base. The mask is edited as per-layer checkboxes in a popup rather than a raw bitmask.
  // Returns true if either was edited this frame.
  bool colliderLayerMaskEditor(const std::shared_ptr<Collider>& collider, const MixedFields& mixed)
  {
    bool edited = false;

    // This collider's own layer: a drag field flanked by -/+ steppers.
    int layer = static_cast<int>(collider->getLayer());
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
      collider->setLayer(static_cast<uint32_t>(std::clamp(layer, 0, 31)));
      edited = mixed.edited("layer");
    }

    // Which layers this collider collides with, as a checklist popup (bit N = layer N). The button is
    // custom-drawn text rather than a stock widget ImGuiItemFlags_MixedValue can format, so a disagreeing
    // mask shows "Mixed" on the button face directly instead.
    uint32_t mask = collider->getMask();
    bool maskEdited = false;
    const bool maskMixed = mixed.contains("mask");

    gc::rowLabel("Collides With");
    ImGui::PushID("ColliderMask");
    if (ImGui::Button(maskMixed ? "Mixed" : maskSummary(mask).c_str(),
                      ImVec2(ImGui::GetContentRegionAvail().x, 0.0f)))
    {
      ImGui::OpenPopup("maskPopup");
    }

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
    ImGui::PopID();

    if (maskEdited)
    {
      collider->setMask(mask);
      edited = mixed.edited("mask");
    }

    return edited;
  }

  // What the material slot needs to name the assigned asset.
  struct SlotSources {
    std::shared_ptr<GpuAssetCache> cache;
    const AssetRegistry* registry = nullptr;
  };

  // Shared by every collider shape but the terrain, whose materials come from its palette.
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

    float bounciness = collider->getBounciness();
    if (gc::accentSlider("Bounciness", &bounciness, 0.0f, 1.0f, mixed.contains("bounciness")))
    {
      collider->setBounciness(bounciness);
      edited = mixed.edited("bounciness") || edited;
    }

    if (ImGui::IsItemHovered())
    {
      ImGui::SetTooltip("How much of its approach speed a contact keeps. Two colliders use the larger of theirs.\n"
                        "0 does not bounce off static geometry; 1 returns to the height it fell from.");
    }

    ImGui::EndDisabled();

    if (replaced && ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
    {
      ImGui::SetTooltip("The material's friction and bounciness replace this and the body's friction.");
    }

    return edited;
  }

  // "Render Collider" checkbox, shared by every collider shape since the flag lives on the Collider base.
  // Returns true if it was edited this frame.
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

  // The fields of a collider that is a round shape along local +Y (capsule, cylinder); radius and height clamp to
  // zero in their setters, so a drag below it holds there. idLabel keeps each type's position and rotation widgets
  // on their own ImGui ids.
  template <typename Shape>
  bool axialShapeEditor(const std::shared_ptr<Shape>& shape, const char* idLabel, const MixedFields& mixed)
  {
    bool edited = false;

    glm::vec3 position = shape->getLocalPosition();
    glm::vec3 rotation = shape->getLocalRotation();

    ImGui::PushID(idLabel);
    if (gc::xyzGuiBoxed("Position", &position.x, &position.y, &position.z, 0.1f, mixed.contains("position")))
    {
      shape->setPosition(position);
      edited = mixed.edited("position");
    }

    if (gc::xyzGuiBoxed("Rotation", &rotation.x, &rotation.y, &rotation.z, 0.1f, mixed.contains("rotation")))
    {
      shape->setRotation(rotation);
      edited = mixed.edited("rotation");
    }
    ImGui::PopID();

    float radius = shape->getLocalRadius();
    if (gc::labeledDrag("Radius", &radius, 0.1f, mixed.contains("radius")))
    {
      shape->setRadius(radius);
      edited = mixed.edited("radius");
    }

    float height = shape->getLocalHeight();
    if (gc::labeledDrag("Height", &height, 0.1f, mixed.contains("height")))
    {
      shape->setHeight(height);
      edited = mixed.edited("height");
    }

    return edited;
  }

  template <typename Shape>
  bool axialColliderEditor(const std::shared_ptr<Component>& component, const char* idLabel,
                           const SlotSources& sources, const MixedFields& mixed)
  {
    const auto shape = std::dynamic_pointer_cast<Shape>(component);
    if (!shape)
    {
      return false;
    }

    bool edited = false;

    if (ComponentEditor::displayHeader(component))
    {
      edited |= colliderRenderGizmoEditor(shape, mixed);

      bool isTrigger = shape->isTrigger();
      if (gc::accentCheckbox("Is Trigger", &isTrigger, mixed.contains("isTrigger")))
      {
        shape->setIsTrigger(isTrigger);
        edited = mixed.edited("isTrigger");
      }

      edited |= colliderSurfaceEditor(shape, sources, mixed);
      edited |= colliderLayerMaskEditor(shape, mixed);
      edited |= axialShapeEditor(shape, idLabel, mixed);
    }

    return edited;
  }

  template <typename Shape>
  void registerAxialEditor(ComponentEditor& componentEditor, const char* displayName, const char* idLabel,
                           const SlotSources& sources)
  {
    componentEditor.registerHandler(displayName,
      [idLabel, sources](const std::shared_ptr<Component>& component, const MixedFields& mixed) -> bool {
      return axialColliderEditor<Shape>(component, idLabel, sources, mixed);
    });
  }

  // The source model slot, the hull vertex count and the Rebuild button. Picking a model builds its hull at
  // once; Rebuild redoes it for the model already set. True when the hull changed.
  bool convexMeshHullEditor(ConvexMeshCollider& collider, const std::shared_ptr<GpuAssetCache>& cache,
                            const AssetRegistry* registry, const MixedFields& mixed)
  {
    bool edited = false;

    const bool hullMixed = mixed.contains("vertices") || mixed.contains("indices") || mixed.contains("sourceModel");

    uuids::uuid dropped;
    const AssetSlotStyle slot{ "convexModelSlot", "Source Model", assetDragDrop::model, true,
                               gc::SecIcon::model, theme::modelPurple };
    // A drop on a mixed selection sets every selected hull to the dropped model on purpose, even when the
    // primary already holds it, so it reports an edit then.
    if (drawAssetSlot(cache, registry, slot, collider.getSourceModel(), dropped, hullMixed))
    {
      edited |= mixed.edited("sourceModel", rebuildHullFromModel(collider, cache.get(), dropped, hullMixed));
    }

    if (hullMixed)
    {
      ImGui::TextDisabled("Hull vertices: Mixed");
    }
    else
    {
      ImGui::TextDisabled("Hull vertices: %zu", collider.getHull().vertices.size());
    }

    // Rebuild would copy the primary object's hull onto every selected object, so it needs agreement.
    ImGui::BeginDisabled(hullMixed || collider.getSourceModel().is_nil() || !cache);
    if (ImGui::Button("Rebuild hull"))
    {
      edited |= mixed.edited("sourceModel",
                             rebuildHullFromModel(collider, cache.get(), collider.getSourceModel()));
    }
    ImGui::EndDisabled();

    if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
    {
      ImGui::SetTooltip("Rebuild the hull from the source model. Only the model's first mesh is used.");
    }

    return edited;
  }

  bool convexMeshOffsetEditor(ConvexMeshCollider& collider, const MixedFields& mixed)
  {
    bool edited = false;

    glm::vec3 position = collider.getLocalPosition();
    glm::vec3 rotation = collider.getLocalRotation();
    glm::vec3 scale = collider.getLocalScale();

    ImGui::PushID("ConvexMeshCollider");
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

  void registerConvexMeshEditor(ComponentEditor& componentEditor, std::shared_ptr<GpuAssetCache> assetCache,
                                const AssetRegistry* assetRegistry)
  {
    componentEditor.registerHandler("Convex Mesh Collider",
      [cache = std::move(assetCache), registry = assetRegistry](const std::shared_ptr<Component>& component,
                                                                 const MixedFields& mixed) -> bool {
      const auto hull = std::dynamic_pointer_cast<ConvexMeshCollider>(component);
      if (!hull)
      {
        return false;
      }

      bool edited = false;

      if (ComponentEditor::displayHeader(component))
      {
        edited |= colliderRenderGizmoEditor(hull, mixed);

        bool isTrigger = hull->isTrigger();
        if (gc::accentCheckbox("Is Trigger", &isTrigger, mixed.contains("isTrigger")))
        {
          hull->setIsTrigger(isTrigger);
          edited = mixed.edited("isTrigger");
        }

        edited |= colliderSurfaceEditor(hull, { cache, registry }, mixed);
        edited |= colliderLayerMaskEditor(hull, mixed);
        edited |= convexMeshOffsetEditor(*hull, mixed);

        ImGui::Spacing();
        edited |= convexMeshHullEditor(*hull, cache, registry, mixed);
      }

      return edited;
    });
  }
}

namespace {
  // The terrain asset is shown as its uuid until the asset registry names terrains.
  void registerTerrainEditor(ComponentEditor& componentEditor, std::shared_ptr<GpuAssetCache> assetCache,
                             const terrain::TerrainStore* terrainStore,
                             std::function<void(const std::shared_ptr<Terrain>&)> drawSculpt,
                             std::function<void(const std::shared_ptr<Terrain>&)> drawMaterials)
  {
    componentEditor.registerHandler("Terrain",
      [assetCache = std::move(assetCache), terrainStore, drawSculpt = std::move(drawSculpt),
       drawMaterials = std::move(drawMaterials)](
        const std::shared_ptr<Component>& component, const MixedFields& mixed) -> bool {
      const auto terrain = std::dynamic_pointer_cast<Terrain>(component);
      if (!terrain)
      {
        return false;
      }

      bool edited = false;

      if (ComponentEditor::displayHeader(component))
      {
        edited |= colliderRenderGizmoEditor(terrain, mixed);

        gc::rowLabel("Terrain");
        const std::string terrainName = terrain->getTerrainUUID().is_nil()
          ? "None" : uuids::to_string(terrain->getTerrainUUID());
        ImGui::TextUnformatted(terrainName.c_str());

        const auto volume = terrain->volume();
        std::optional<size_t> held;
        if (volume)
        {
          held = volume->chunks().size();
        }

        const terrain::TerrainDescription* description = terrainStore
          ? terrainStore->description(terrain->getTerrainUUID()) : nullptr;
        const bool arrived = terrainStore && terrainStore->holdsWholeTerrain(terrain->getTerrainUUID());
        const std::string chunksText = terrain::terrainChunksText(
          held, description && !arrived ? description->chunkCount : 0);
        gc::rowLabel("Chunks");
        ImGui::TextUnformatted(chunksText.c_str());

        const terrain::TerrainSurfaceStatus surface = assetCache
          ? assetCache->terrainSurfaceStatus(terrain->getTerrainUUID()) : terrain::TerrainSurfaceStatus{};
        const std::string surfaceText = terrain::terrainSurfaceText(surface);
        gc::rowLabel("Surface");
        ImGui::TextUnformatted(surfaceText.c_str());

        if (drawSculpt)
        {
          drawSculpt(terrain);
        }

        if (drawMaterials)
        {
          drawMaterials(terrain);
        }

        bool collisionEnabled = terrain->getCollisionEnabled();
        if (gc::accentCheckbox("Collision", &collisionEnabled, mixed.contains("collisionEnabled")))
        {
          terrain->setCollisionEnabled(collisionEnabled);
          edited = mixed.edited("collisionEnabled");
        }

        bool castShadows = terrain->getCastShadows();
        if (gc::accentCheckbox("Cast Shadows", &castShadows, mixed.contains("castShadows")))
        {
          terrain->setCastShadows(castShadows);
          edited = mixed.edited("castShadows");
        }

        gc::rowLabel("Open Sides");
        if (ImGui::IsItemHovered())
        {
          ImGui::SetTooltip("%s", "Leaves the surface open on the checked sides, where the outermost sample column only "
                                  "shapes normals. For tiles that share columns with a neighbor. A side opens only "
                                  "when every object drawing this terrain checks it.");
        }

        const struct { const char* label; terrain::TerrainSide side; } sides[] = {
          { "-X", terrain::minX }, { "+X", terrain::maxX }, { "-Z", terrain::minZ }, { "+Z", terrain::maxZ }
        };

        uint8_t openSides = terrain->getOpenSides();
        for (const auto& [label, side] : sides)
        {
          bool open = (openSides & side) != 0;
          if (gc::accentCheckbox(label, &open, mixed.contains("openSides")))
          {
            openSides = static_cast<uint8_t>(open ? openSides | side : openSides & ~side);
            terrain->setOpenSides(openSides);
            edited = mixed.edited("openSides");
          }
        }

        edited |= colliderLayerMaskEditor(terrain, mixed);
      }

      return edited;
    });
  }
}

void registerColliderEditors(ComponentEditor& componentEditor, std::shared_ptr<GpuAssetCache> assetCache,
                             const AssetRegistry* assetRegistry, const terrain::TerrainStore* terrainStore,
                             std::function<void(const std::shared_ptr<Terrain>&)> drawSculpt,
                             std::function<void(const std::shared_ptr<Terrain>&)> drawMaterials)
{
  const SlotSources sources{ assetCache, assetRegistry };
  registerConvexMeshEditor(componentEditor, assetCache, assetRegistry);
  registerTerrainEditor(componentEditor, std::move(assetCache), terrainStore, std::move(drawSculpt),
                        std::move(drawMaterials));

  // Keyed by display name (componentTypeToString), since both colliders share a component type and
  // differ only by subType.
  componentEditor.registerHandler("Box Collider",
    [sources](const std::shared_ptr<Component>& component, const MixedFields& mixed) -> bool {
    const auto box = std::dynamic_pointer_cast<BoxCollider>(component);
    if (!box)
    {
      return false;
    }

    bool edited = false;

    if (ComponentEditor::displayHeader(component))
    {
      edited |= colliderRenderGizmoEditor(box, mixed);

      bool isTrigger = box->isTrigger();
      if (gc::accentCheckbox("Is Trigger", &isTrigger, mixed.contains("isTrigger")))
      {
        box->setIsTrigger(isTrigger);
        edited = mixed.edited("isTrigger");
      }

      edited |= colliderSurfaceEditor(box, sources, mixed);
      edited |= colliderLayerMaskEditor(box, mixed);

      glm::vec3 position = box->getLocalPosition();
      glm::vec3 rotation = box->getLocalRotation();
      glm::vec3 scale = box->getLocalScale();

      ImGui::PushID("BoxCollider");
      if (gc::xyzGuiBoxed("Position", &position.x, &position.y, &position.z, 0.1f, mixed.contains("position")))
      {
        box->setPosition(position);
        edited = mixed.edited("position");
      }

      if (gc::xyzGuiBoxed("Rotation", &rotation.x, &rotation.y, &rotation.z, 0.1f, mixed.contains("rotation")))
      {
        box->setRotation(rotation);
        edited = mixed.edited("rotation");
      }

      if (gc::xyzGuiBoxed("Scale", &scale.x, &scale.y, &scale.z, 0.1f, mixed.contains("scale")))
      {
        box->setScale(scale);
        edited = mixed.edited("scale");
      }
      ImGui::PopID();
    }

    return edited;
  });

  componentEditor.registerHandler("Sphere Collider",
    [sources](const std::shared_ptr<Component>& component, const MixedFields& mixed) -> bool {
    const auto sphere = std::dynamic_pointer_cast<SphereCollider>(component);
    if (!sphere)
    {
      return false;
    }

    bool edited = false;

    if (ComponentEditor::displayHeader(component))
    {
      edited |= colliderRenderGizmoEditor(sphere, mixed);

      bool isTrigger = sphere->isTrigger();
      if (gc::accentCheckbox("Is Trigger", &isTrigger, mixed.contains("isTrigger")))
      {
        sphere->setIsTrigger(isTrigger);
        edited = mixed.edited("isTrigger");
      }

      edited |= colliderSurfaceEditor(sphere, sources, mixed);
      edited |= colliderLayerMaskEditor(sphere, mixed);

      float radius = sphere->getLocalRadius();
      if (gc::labeledDrag("Radius", &radius, 0.1f, mixed.contains("radius")))
      {
        sphere->setRadius(radius);
        edited = mixed.edited("radius");
      }

      glm::vec3 position = sphere->getLocalPosition();
      ImGui::PushID("SphereCollider");
      if (gc::xyzGuiBoxed("Position", &position.x, &position.y, &position.z, 0.1f, mixed.contains("position")))
      {
        sphere->setPosition(position);
        edited = mixed.edited("position");
      }
      ImGui::PopID();
    }

    return edited;
  });

  registerAxialEditor<CapsuleCollider>(componentEditor, "Capsule Collider", "CapsuleCollider", sources);
  registerAxialEditor<CylinderCollider>(componentEditor, "Cylinder Collider", "CylinderCollider", sources);

  // The collider debug gizmo (the shape drawn as an outline when "Render Collider"
  // is on) is handled by ECS3DRender's RenderSystem via GpuAssetCache::getColliderGizmo.
}
