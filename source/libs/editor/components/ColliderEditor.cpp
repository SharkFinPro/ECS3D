#include "ColliderEditor.h"
#include "AssetSlot.h"
#include "ConvexHullFromModel.h"
#include "ModelShapeFromCache.h"
#include "StaticMeshRebuild.h"
#include "../AssetDragDrop.h"
#include "../AssetDisplay.h"
#include "../ComponentEditor.h"
#include "../GuiComponents.h"
#include "../MixedFields.h"
#include "../TerrainReadout.h"
#include <GpuAssetCache.h>
#include <terrain/TerrainStore.h>
#include <objects/components/collisions/Collider.h>
#include <objects/components/collisions/BoxCollider.h>
#include <objects/components/collisions/CapsuleCollider.h>
#include <objects/components/collisions/ConvexMeshCollider.h>
#include <objects/components/collisions/CylinderCollider.h>
#include <objects/components/collisions/SphereCollider.h>
#include <objects/components/collisions/StaticMeshCollider.h>
#include <objects/Object.h>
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
                           const MixedFields& mixed)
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

      edited |= colliderLayerMaskEditor(shape, mixed);
      edited |= axialShapeEditor(shape, idLabel, mixed);
    }

    return edited;
  }

  bool capsuleColliderEditor(const std::shared_ptr<Component>& component, const MixedFields& mixed)
  {
    return axialColliderEditor<CapsuleCollider>(component, "CapsuleCollider", mixed);
  }

  bool cylinderColliderEditor(const std::shared_ptr<Component>& component, const MixedFields& mixed)
  {
    return axialColliderEditor<CylinderCollider>(component, "CylinderCollider", mixed);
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

  // The offset position, rotation and scale of a collider shaped by a model.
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

        edited |= colliderLayerMaskEditor(hull, mixed);
        edited |= meshOffsetEditor(*hull, "ConvexMeshCollider", mixed);

        ImGui::Spacing();
        edited |= convexMeshHullEditor(*hull, cache, registry, mixed);
      }

      return edited;
    });
  }
}

namespace {
  // The welded size of a model too big as the renderer holds it, so that it is welded once and not every frame.
  struct WeldedSize {
    uuids::uuid model;
    std::size_t rawVertices = 0;
    ModelSize size;
  };

  struct StaticMeshEditorState {
    RebuildRefusal refusal;
    WeldedSize welded;
  };

  std::optional<ModelSize> colliderModelSize(GpuAssetCache& cache, const uuids::uuid& model, WeldedSize& welded)
  {
    const auto raw = readModelSize(cache, model);
    if (!raw || staticMeshProblem(raw).empty())
    {
      return raw;
    }

    if (welded.model != model || welded.rawVertices != raw->vertices)
    {
      auto shape = readModelShape(cache, model);
      if (!shape)
      {
        return std::nullopt;
      }

      welded = { model, raw->vertices, modelSizeOf(weldModelShape(std::move(*shape))) };
    }

    return welded.size;
  }

  bool rebuildStaticMeshFromModel(StaticMeshCollider& collider, GpuAssetCache& cache, const uuids::uuid& model,
                                  RebuildRefusal& refusal, const bool reportUnchanged = false)
  {
    auto build = rebuildStaticMesh(collider, readModelShape(cache, model), model, reportUnchanged);
    refusal.set(model, std::move(build.problem));

    return build.changed;
  }

  // Why the collider has not the mesh of its source model, and why another could not be used. A mixed selection has
  // no one source model to speak of.
  void staticMeshNotes(const StaticMeshCollider& collider, GpuAssetCache* cache, const AssetRegistry* registry,
                       StaticMeshEditorState& state, const bool meshMixed)
  {
    const auto& source = collider.getSourceModel();
    std::string sourceProblem;
    if (!meshMixed && cache && !source.is_nil())
    {
      sourceProblem = staticMeshProblem(colliderModelSize(*cache, source, state.welded));
    }

    if (!sourceProblem.empty())
    {
      gc::textWrappedColored(theme::t3, sourceProblem.c_str());
    }

    const auto& refusal = state.refusal;
    if (!refusal.problem().empty() && (refusal.model() != source || refusal.problem() != sourceProblem))
    {
      const auto* record = registry ? registry->getByUUID(refusal.model()) : nullptr;
      const auto name = record ? assetDisplay::name(*record) : std::string{ "the model" };
      gc::textWrappedColored(theme::t3, refusal.text(name).c_str());
    }
  }

  void staticMeshCounts(const StaticMeshCollider& collider, const bool meshMixed)
  {
    if (meshMixed)
    {
      ImGui::TextDisabled("Mesh: Mixed");
      return;
    }

    const auto& mesh = collider.getMesh();
    ImGui::TextDisabled("Vertices: %zu", mesh ? mesh->positions().size() : std::size_t{ 0 });
    ImGui::TextDisabled("Triangles: %zu", mesh ? mesh->triangleCount() : std::size_t{ 0 });
  }

  // True when the button was pressed and the mesh changed.
  bool staticMeshRebuildButton(StaticMeshCollider& collider, GpuAssetCache* cache, RebuildRefusal& refusal,
                               const bool meshMixed)
  {
    bool changed = false;

    // Rebuild would copy the primary object's mesh onto every selected object, so it needs agreement.
    ImGui::BeginDisabled(meshMixed || collider.getSourceModel().is_nil() || !cache);
    if (ImGui::Button("Rebuild mesh"))
    {
      changed = rebuildStaticMeshFromModel(collider, *cache, collider.getSourceModel(), refusal);
    }
    ImGui::EndDisabled();

    if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
    {
      ImGui::SetTooltip("Rebuild the mesh from the source model.");
    }

    return changed;
  }

  // The source model slot, the mesh's counts and the Rebuild button. Picking a model builds its mesh at once;
  // Rebuild redoes it for the model already set. True when the mesh changed.
  bool staticMeshSourceEditor(StaticMeshCollider& collider, const std::shared_ptr<GpuAssetCache>& cache,
                              const AssetRegistry* registry, StaticMeshEditorState& state, const MixedFields& mixed)
  {
    bool edited = false;

    const bool meshMixed = mixed.contains("mesh") || mixed.contains("sourceModel");

    uuids::uuid dropped;
    const AssetSlotStyle slot{ "staticMeshModelSlot", "Source Model", assetDragDrop::model, true,
                               gc::SecIcon::model, theme::modelPurple };
    if (drawAssetSlot(cache, registry, slot, collider.getSourceModel(), dropped, meshMixed) && cache)
    {
      edited |= mixed.edited("sourceModel",
                             rebuildStaticMeshFromModel(collider, *cache, dropped, state.refusal, meshMixed));
    }

    staticMeshCounts(collider, meshMixed);
    edited |= mixed.edited("sourceModel", staticMeshRebuildButton(collider, cache.get(), state.refusal, meshMixed));

    staticMeshNotes(collider, cache.get(), registry, state, meshMixed);

    return edited;
  }

  void registerStaticMeshEditor(ComponentEditor& componentEditor, std::shared_ptr<GpuAssetCache> assetCache,
                                const AssetRegistry* assetRegistry)
  {
    componentEditor.registerHandler("Static Mesh Collider",
      [cache = std::move(assetCache), registry = assetRegistry, state = std::make_shared<StaticMeshEditorState>()](
        const std::shared_ptr<Component>& component, const MixedFields& mixed) -> bool {
      const auto collider = std::dynamic_pointer_cast<StaticMeshCollider>(component);
      if (!collider)
      {
        return false;
      }

      state->refusal.drawn(collider->getOwner()->getUUID(), ImGui::GetID("staticMeshRefusal"), ImGui::GetFrameCount());
      if (!ComponentEditor::displayHeader(component))
      {
        return false;
      }

      bool edited = colliderRenderGizmoEditor(collider, mixed);

      if (collider->getOwner()->getComponents().contains(ComponentType::rigidBody))
      {
        gc::textWrappedColored(theme::t3, "The Rigid Body is ignored: a static mesh never moves.");
      }

      edited |= colliderLayerMaskEditor(collider, mixed);
      edited |= meshOffsetEditor(*collider, "StaticMeshCollider", mixed);

      ImGui::Spacing();
      edited |= staticMeshSourceEditor(*collider, cache, registry, *state, mixed);

      return edited;
    });
  }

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
  registerConvexMeshEditor(componentEditor, assetCache, assetRegistry);
  registerStaticMeshEditor(componentEditor, assetCache, assetRegistry);
  registerTerrainEditor(componentEditor, std::move(assetCache), terrainStore, std::move(drawSculpt),
                        std::move(drawMaterials));

  // Keyed by display name (componentTypeToString), since both colliders share a component type and
  // differ only by subType.
  componentEditor.registerHandler("Box Collider",
    [](const std::shared_ptr<Component>& component, const MixedFields& mixed) -> bool {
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
    [](const std::shared_ptr<Component>& component, const MixedFields& mixed) -> bool {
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

  componentEditor.registerHandler("Capsule Collider", capsuleColliderEditor);
  componentEditor.registerHandler("Cylinder Collider", cylinderColliderEditor);

  // The collider debug gizmo (the shape drawn as an outline when "Render Collider"
  // is on) is handled by ECS3DRender's RenderSystem via GpuAssetCache::getColliderGizmo.
}
