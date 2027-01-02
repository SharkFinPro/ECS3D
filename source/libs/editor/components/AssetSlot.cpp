#include "AssetSlot.h"
#include "../AssetDisplay.h"
#include "../AssetDragDrop.h"
#include <assets/AssetRegistry.h>
#include <GpuAssetCache.h>
#include <TextureThumbnails.h>
#include <string>

namespace {
  std::optional<uuids::uuid> payloadAsset(const ImGuiPayload& payload)
  {
    return uuids::uuid::from_string(std::string(static_cast<const char*>(payload.Data), payload.DataSize));
  }

  // Asked before the drop is accepted, so a refused asset gets no highlight.
  bool refusesDragged(const AssetSlotStyle& style)
  {
    const ImGuiPayload* payload = style.accepts ? ImGui::GetDragDropPayload() : nullptr;
    if (!payload || !payload->IsDataType(style.payloadId))
    {
      return false;
    }

    const auto asset = payloadAsset(*payload);

    return !asset || !style.accepts(*asset);
  }
}

SlotThumbnail assetThumbnail(const std::shared_ptr<GpuAssetCache>& cache, const uuids::uuid& asset,
                             const AssetType type)
{
  auto* thumbnails = cache ? cache->thumbnails() : nullptr;
  const auto record = thumbnails ? cache->getAssetRegistry()->getByUUIDOfType(asset, type) : nullptr;
  if (!record)
  {
    return {};
  }

  const auto tile = thumbnails->tile(uuids::to_string(asset), record->path);
  if (!tile)
  {
    return {};
  }

  return { static_cast<ImTextureID>(tile->texture),
           { ImVec2(tile->uv.u0, tile->uv.v0), ImVec2(tile->uv.u1, tile->uv.v1), tile->aspect } };
}

SlotThumbnail textureThumbnail(const std::shared_ptr<GpuAssetCache>& cache, const uuids::uuid& texture)
{
  return assetThumbnail(cache, texture, AssetType::Texture);
}

bool drawAssetSlot(const std::shared_ptr<GpuAssetCache>& cache, const AssetRegistry* registry,
                   const AssetSlotStyle& style, const uuids::uuid& current, uuids::uuid& outUUID, const bool mixed)
{
  std::string name = assetDragDrop::emptySlotName(current, mixed, style.unresolved);
  SlotThumbnail thumb;

  if (registry && !mixed)
  {
    if (const auto* record = assetDragDrop::slotRecord(*registry, style.payloadId, current))
    {
      name = assetDisplay::name(*record);

      if (style.showsThumbnail)
      {
        thumb = assetThumbnail(cache, current, record->type);
      }
    }
  }

  gc::assetRefRow(style.id, style.kind, name.c_str(), thumb.texture, style.icon, style.iconColor, thumb.region);

  bool dropped = false;
  if (ImGui::BeginDragDropTarget())
  {
    const ImGuiPayload* payload = refusesDragged(style) ? nullptr : ImGui::AcceptDragDropPayload(style.payloadId);
    if (payload)
    {
      if (const auto parsed = payloadAsset(*payload))
      {
        outUUID = parsed.value();
        dropped = true;
      }
    }

    ImGui::EndDragDropTarget();
  }

  return dropped;
}

std::optional<uuids::uuid> drawPhysicsMaterialSlot(const std::shared_ptr<GpuAssetCache>& cache,
                                                   const AssetRegistry* registry, const uuids::uuid& current,
                                                   const bool mixed)
{
  const AssetSlotStyle style{ "materialSlot", "Material", assetDragDrop::physicsMaterial, false,
                              assetDisplay::icon(AssetType::PhysicsMaterial),
                              assetDisplay::color(AssetType::PhysicsMaterial), "Missing material" };

  std::optional<uuids::uuid> chosen;
  uuids::uuid dropped;

  if (drawAssetSlot(cache, registry, style, current, dropped, mixed))
  {
    chosen = dropped;
  }

  ImGui::BeginDisabled(current.is_nil() && !mixed);
  if (ImGui::SmallButton("Clear##physicsMaterial"))
  {
    chosen = uuids::uuid{};
  }
  ImGui::EndDisabled();

  return chosen;
}
