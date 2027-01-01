#include "AssetSlot.h"
#include "../AssetDisplay.h"
#include "../AssetDragDrop.h"
#include <assets/AssetRegistry.h>
#include <GpuAssetCache.h>
#include <TextureThumbnails.h>
#include <string>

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
    if (const ImGuiPayload* payload = ImGui::AcceptDragDropPayload(style.payloadId))
    {
      const std::string uuidStr(static_cast<const char*>(payload->Data), payload->DataSize);
      if (const auto parsed = uuids::uuid::from_string(uuidStr))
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
