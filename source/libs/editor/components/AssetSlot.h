#ifndef ASSETSLOT_H
#define ASSETSLOT_H

#include "../GuiComponents.h"
#include <assets/AssetRegistry.h>
#include <imgui.h>
#include <functional>
#include <memory>
#include <optional>
#include <uuid.h>

class GpuAssetCache;

// What an asset reference slot shows and accepts.
struct AssetSlotStyle {
  const char* id;
  const char* kind;
  const char* payloadId;
  bool showsThumbnail;
  gc::SecIcon icon;
  ImVec4 iconColor;
  // Shown for a uuid that names no asset of the slot's type.
  const char* unresolved = "None";
  // Which assets of the type a drop may assign; all of them when empty.
  std::function<bool(const uuids::uuid&)> accepts = {};
};

// An asset's small picture: the image to draw, and the part of it that holds the picture.
struct SlotThumbnail {
  ImTextureID texture = 0;
  gc::ThumbRegion region{};
};

// Never loads the asset itself. type is Texture or Model. texture is 0 until the thumbnail is ready, and for
// good where there is none to give (no cache or thumbnails, an unknown uuid, a file that cannot be read).
[[nodiscard]] SlotThumbnail assetThumbnail(const std::shared_ptr<GpuAssetCache>& cache, const uuids::uuid& asset,
                                           AssetType type);

[[nodiscard]] SlotThumbnail textureThumbnail(const std::shared_ptr<GpuAssetCache>& cache, const uuids::uuid& texture);

// An asset reference slot: shows the assigned asset's thumbnail or icon and filename, and accepts an asset
// of style.payloadId that style.accepts dropped onto it. Returns true (and fills outUUID) when something is dropped this
// frame. cache and registry may be null, in which case the slot shows the type icon. A mixed slot (the
// selected objects disagree) shows "Mixed" instead of an asset.
bool drawAssetSlot(const std::shared_ptr<GpuAssetCache>& cache, const AssetRegistry* registry,
                   const AssetSlotStyle& style, const uuids::uuid& current, uuids::uuid& outUUID,
                   bool mixed = false);

// A physics material slot with its Clear button. Returns the material dropped on it, the nil uuid for Clear, or
// nothing when neither happened.
[[nodiscard]] std::optional<uuids::uuid> drawPhysicsMaterialSlot(const std::shared_ptr<GpuAssetCache>& cache,
                                                                 const AssetRegistry* registry,
                                                                 const uuids::uuid& current, bool mixed = false);

#endif //ASSETSLOT_H
