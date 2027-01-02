#include "BoneMask.h"
#include "Skeleton.h"

std::vector<uint32_t> bonesUnder(const Skeleton& skeleton, const std::string_view bone)
{
  const auto& bones = skeleton.getBones();
  const int root = skeleton.findBone(bone);

  std::vector<bool> under(bones.size());
  std::vector<uint32_t> result;

  // Parents come before their children, so one pass reaches every descendant.
  for (std::size_t i = 0; i < bones.size(); ++i)
  {
    const int parent = bones[i].parent;
    under[i] = bone.empty() || static_cast<int>(i) == root || (parent >= 0 && under[static_cast<std::size_t>(parent)]);

    if (under[i])
    {
      result.push_back(static_cast<uint32_t>(i));
    }
  }

  return result;
}
