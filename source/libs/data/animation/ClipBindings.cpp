#include "ClipBindings.h"

std::shared_ptr<const BoundClip> ClipBindings::get(const std::shared_ptr<const AnimationClipAsset>& clip,
                                                   const std::shared_ptr<const SkeletonAsset>& skeleton)
{
  if (!clip || !skeleton)
  {
    return nullptr;
  }

  const std::scoped_lock lock(m_mutex);

  auto& bound = m_bound[{ clip.get(), skeleton.get() }];
  if (!bound)
  {
    bound = std::make_shared<const BoundClip>(BoundClip{ clip, skeleton, bindClip(clip->clip, skeleton->skeleton) });
  }

  return bound;
}

void ClipBindings::clear()
{
  const std::scoped_lock lock(m_mutex);
  m_bound.clear();
}
