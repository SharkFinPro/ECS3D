#include "StaticMeshColliderEditor.h"
#include "AssetSlot.h"
#include "ColliderSharedEditors.h"
#include "ModelShapeFromCache.h"
#include "StaticMeshRebuild.h"
#include "../AssetDisplay.h"
#include "../AssetDragDrop.h"
#include "../ComponentEditor.h"
#include "../GuiComponents.h"
#include "../MixedFields.h"
#include <GpuAssetCache.h>
#include <objects/Object.h>
#include <objects/components/collisions/StaticMeshCollider.h>
#include <uuid.h>
#include <imgui.h>
#include <cstddef>
#include <memory>
#include <optional>
#include <string>
#include <utility>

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
}

void registerStaticMeshColliderEditor(ComponentEditor& componentEditor, std::shared_ptr<GpuAssetCache> assetCache,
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

    edited |= colliderSurfaceEditor(collider, { cache, registry }, mixed);
    edited |= colliderLayerMaskEditor(collider, mixed);
    edited |= meshOffsetEditor(*collider, "StaticMeshCollider", mixed);

    ImGui::Spacing();
    edited |= staticMeshSourceEditor(*collider, cache, registry, *state, mixed);

    return edited;
  });
}
