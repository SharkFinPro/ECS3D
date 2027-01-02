#ifndef ANIMATIONASSETINSPECTOR_H
#define ANIMATIONASSETINSPECTOR_H

#include "AnimationAssetDetails.h"
#include <uuid.h>
#include <string>

struct AssetRecord;

// The Inspector's body for a skeleton or an animation clip. It only reads, so it works on a read-only server and
// while the scene runs.
class AnimationAssetInspector {
public:
  void setAssetRegistry(const AssetRegistry* registry);

  void display(const AssetRecord& record) const;

private:
  void displaySkeleton(const uuids::uuid& uuid) const;

  void displayBoneTree(const uuids::uuid& uuid, const Skeleton& skeleton) const;

  void displayClip(const uuids::uuid& uuid) const;

  void displayClipDetails(const AnimationClipAsset& clip) const;

  // The asset's display name, or "-" when it is not registered.
  [[nodiscard]] std::string assetName(const uuids::uuid& uuid) const;

  const AssetRegistry* m_assetRegistry = nullptr;
};

#endif //ANIMATIONASSETINSPECTOR_H
