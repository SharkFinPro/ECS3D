#ifndef CLIPBINDINGS_H
#define CLIPBINDINGS_H

#include "PoseMath.h"
#include "../assets/AnimationAssets.h"
#include <map>
#include <memory>
#include <mutex>
#include <utility>

// A clip bound to a skeleton; holds both so that neither address can be another's while it is cached.
struct BoundClip {
  std::shared_ptr<const AnimationClipAsset> clip;
  std::shared_ptr<const SkeletonAsset> skeleton;
  ClipBinding binding;
};

// One binding per clip and skeleton. Any thread.
class ClipBindings {
public:
  // Nothing without both.
  [[nodiscard]] std::shared_ptr<const BoundClip> get(const std::shared_ptr<const AnimationClipAsset>& clip,
                                                     const std::shared_ptr<const SkeletonAsset>& skeleton);
  void clear();

private:
  using Key = std::pair<const AnimationClipAsset*, const SkeletonAsset*>;

  std::mutex m_mutex;
  std::map<Key, std::shared_ptr<const BoundClip>> m_bound;
};

#endif //CLIPBINDINGS_H
