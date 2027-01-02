#include "AnimationPose.h"
#include "RigImport.h"
#include <animation/AnimationPlayback.h>
#include <animation/Skeleton.h>
#include <assets/AssetRegistry.h>
#include <objects/components/Animator.h>
#include <objects/components/FiniteCheck.h>
#include <algorithm>
#include <cmath>
#include <cstddef>

namespace {
  BoneTransform toData(const vke::BoneTransform& bone)
  {
    return { .rotation = bone.rotation, .translation = bone.translation, .scale = bone.scale };
  }

  vke::BoneTransform toEngine(const BoneTransform& bone)
  {
    return { .rotation = bone.rotation, .translation = bone.translation, .scale = bone.scale };
  }

  bool isFiniteBone(const vke::BoneTransform& bone)
  {
    const auto& rotation = bone.rotation;

    return finiteCheck::isFinite(rotation.w) && finiteCheck::isFinite(rotation.x) &&
           finiteCheck::isFinite(rotation.y) && finiteCheck::isFinite(rotation.z) &&
           finiteCheck::isFinite(bone.translation) && finiteCheck::isFinite(bone.scale);
  }

  // The bone's own rest on its parent's transform; parents come first.
  vke::BoneTransform restOn(const std::vector<vke::BoneTransform>& pose, const std::size_t bone, const int32_t parent,
                            const vke::BoneTransform& rest)
  {
    if (parent < 0 || static_cast<std::size_t>(parent) >= bone)
    {
      return rest;
    }

    return toEngine(compose(toData(pose[static_cast<std::size_t>(parent)]), toData(rest)));
  }
}

RigSkeleton matchRigSkeleton(std::shared_ptr<const SkeletonAsset> asset, const std::span<const vke::RigBone> bones)
{
  RigSkeleton rig{ .asset = std::move(asset), .boneOf = {} };
  rig.boneOf.reserve(bones.size());

  for (const auto& name : rigBoneNames(bones))
  {
    rig.boneOf.push_back(rig.asset ? rig.asset->skeleton.findBone(name) : -1);
  }

  return rig;
}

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

void RigPlayback::update(const AnimationFrame& frame, Animator* animator, const AssetRegistry& assets,
                         ClipBindings& bindings, const RigSkeleton& skeleton,
                         const std::span<const vke::RigBone> bones)
{
  Source source{ .skeleton = skeleton.asset };

  if (frame.stopped || !animator)
  {
    if (animator)
    {
      // Dropped, so that none of them plays once the scene runs.
      static_cast<void>(animator->takeArrivedStates());
    }

    m_timeline.clear();
    m_transition.clear();
    m_held.reset();

    if (frame.stopped && frame.preview)
    {
      source = previewSource(*frame.preview, assets, bindings, skeleton.asset);
    }
  }
  else
  {
    follow(frame, *animator, assets, bindings, skeleton.asset);

    const auto start = static_cast<double>(m_transition.current()->state.startTick);
    source = playingSource(m_held.value_or(ShownTick{ .tick = start }), assets, bindings, skeleton.asset);
  }

  const bool otherBones = takeModelBones(skeleton, bones);
  if (!otherBones && source == m_source)
  {
    return;
  }

  m_source = std::move(source);

  // In order: sample, fade and glide, solve, resolve.
  sample(*m_source);
  fade(*m_source);
  resolve(*m_source);
  accept(otherBones);
}

std::span<const vke::BoneTransform> RigPlayback::pose() const
{
  return m_pose;
}

void RigPlayback::follow(const AnimationFrame& frame, Animator& animator, const AssetRegistry& assets,
                         ClipBindings& bindings, const std::shared_ptr<const SkeletonAsset>& skeleton)
{
  const auto arrived = animator.takeArrivedStates();

  // Before the states are received, so that one arriving with the pause counts as after it.
  if (!frame.shown)
  {
    m_timeline.notePause();
  }

  // With nothing shown only the newest counts, so a joiner or a new object uses it at once.
  if (m_timeline.newest())
  {
    for (const auto& state : arrived)
    {
      m_timeline.receive(state);
    }
  }

  // Also covers a state that did not come through unpack.
  m_timeline.receive(animator.getState());

  if (!m_transition.current())
  {
    m_transition.start(*m_timeline.shown());
  }

  if (frame.shown)
  {
    m_timeline.advance(frame.shown->tick, [&](const AnimationState& state, const bool resumed) {
      takeOver(state, resumed, frame.shown->tickSeconds, assets, bindings, skeleton);
    });
    m_transition.settle(frame.shown->tick, frame.shown->tickSeconds);
    m_held = frame.shown;
  }
}

void RigPlayback::takeOver(const AnimationState& state, const bool resumed, const float tickSeconds,
                           const AssetRegistry& assets, ClipBindings& bindings,
                           const std::shared_ptr<const SkeletonAsset>& skeleton)
{
  // The pose at the new state's start rather than the last one drawn, which depends on the frame rate.
  if (m_transition.keepsPose(state, resumed, tickSeconds))
  {
    const ShownTick start{ .tick = static_cast<double>(state.startTick), .tickSeconds = tickSeconds };
    const auto source = playingSource(start, assets, bindings, skeleton);

    sample(source);
    fade(source);
    m_from = m_local;
    m_fromSkeleton = skeleton;
    ++m_kept;
  }

  const auto clip = state.clip.is_nil() ? nullptr : assets.animationClip(state.clip);
  m_transition.takeOver(state, resumed, tickSeconds, clip ? clip->clip.duration : 0.0f);
}

RigPlayback::Source RigPlayback::playingSource(const ShownTick& tick, const AssetRegistry& assets,
                                               ClipBindings& bindings,
                                               const std::shared_ptr<const SkeletonAsset>& skeleton) const
{
  Source source{ .skeleton = skeleton };
  source.to = playing(*m_transition.current(), tick, assets, bindings, skeleton);

  const float weight = m_transition.weight(tick.tick, tick.tickSeconds);
  const auto* from = m_transition.from();

  // A kept pose is of one skeleton; on another the current state shows at once.
  if (weight >= 1.0f || (!from && m_fromSkeleton != skeleton))
  {
    return source;
  }

  if (from)
  {
    source.from = playing(*from, tick, assets, bindings, skeleton);
  }
  else
  {
    source.kept = m_kept;
  }

  source.weight = weight;

  return source;
}

RigPlayback::Playing RigPlayback::playing(const PlayedState& played, const ShownTick& tick,
                                          const AssetRegistry& assets, ClipBindings& bindings,
                                          const std::shared_ptr<const SkeletonAsset>& skeleton) const
{
  const auto clip = boundClip(played.state.clip, assets, bindings, skeleton);

  if (!clip)
  {
    return {};
  }

  return { .clip = clip,
           .phase = played.phaseAtTick(tick.tick, tick.tickSeconds, clip->clip->clip.duration),
           .loop = played.state.loop };
}

RigPlayback::Source RigPlayback::previewSource(const ClipPreview& preview, const AssetRegistry& assets,
                                               ClipBindings& bindings,
                                               const std::shared_ptr<const SkeletonAsset>& skeleton) const
{
  Source source{ .skeleton = skeleton };
  source.to = { .clip = boundClip(preview.clip, assets, bindings, skeleton),
                .phase = std::isfinite(preview.phase) ? std::clamp(preview.phase, 0.0f, 1.0f) : 0.0f,
                .loop = false };

  return source;
}

std::shared_ptr<const BoundClip> RigPlayback::boundClip(const uuids::uuid& clip, const AssetRegistry& assets,
                                                        ClipBindings& bindings,
                                                        const std::shared_ptr<const SkeletonAsset>& skeleton) const
{
  const auto asset = clip.is_nil() ? nullptr : assets.animationClip(clip);

  if (!asset || !skeleton)
  {
    return nullptr;
  }

  const auto isBound = [&](const Playing& last) {
    return last.clip && last.clip->clip == asset && last.clip->skeleton == skeleton;
  };

  // Reused, so that an ordinary frame does not lock the bindings.
  if (m_source && isBound(m_source->to))
  {
    return m_source->to.clip;
  }

  if (m_source && m_source->from && isBound(*m_source->from))
  {
    return m_source->from->clip;
  }

  return bindings.get(asset, skeleton);
}

bool RigPlayback::takeModelBones(const RigSkeleton& skeleton, const std::span<const vke::RigBone> bones)
{
  bool changed = m_bones.size() != bones.size();
  m_bones.resize(bones.size());

  for (std::size_t i = 0; i < bones.size(); ++i)
  {
    const ModelBone bone{ .skeletonBone = i < skeleton.boneOf.size() ? skeleton.boneOf[i] : -1,
                          .parent = bones[i].parent,
                          .rest = bones[i].rest };

    if (bone != m_bones[i])
    {
      m_bones[i] = bone;
      changed = true;
    }
  }

  return changed;
}

void RigPlayback::samplePlaying(const Playing& playing, const SkeletonAsset* skeleton, Pose& out)
{
  if (playing.clip)
  {
    const auto& clip = playing.clip->clip->clip;
    samplePose(clip, playing.clip->binding, playing.phase * clip.duration, playing.loop, out);
    return;
  }

  out.clear();

  if (skeleton)
  {
    for (const auto& bone : skeleton->skeleton.getBones())
    {
      out.push_back(bone.rest);
    }
  }
}

void RigPlayback::sample(const Source& source)
{
  samplePlaying(source.to, source.skeleton.get(), m_local);
}

void RigPlayback::fade(const Source& source)
{
  if (source.weight >= 1.0f)
  {
    return;
  }

  if (source.from)
  {
    samplePlaying(*source.from, source.skeleton.get(), m_from);
  }

  blendPoses(m_from, m_local, source.weight, m_local);
}

void RigPlayback::resolve(const Source& source)
{
  m_model.clear();

  if (source.skeleton)
  {
    resolveModelPose(source.skeleton->skeleton, m_local, m_model);
  }

  m_next.resize(m_bones.size());

  for (std::size_t i = 0; i < m_bones.size(); ++i)
  {
    const auto& bone = m_bones[i];
    const bool matched = bone.skeletonBone >= 0 && static_cast<std::size_t>(bone.skeletonBone) < m_model.size();

    m_next[i] = matched ? toEngine(m_model[static_cast<std::size_t>(bone.skeletonBone)])
                        : restOn(m_next, i, bone.parent, bone.rest);
  }
}

void RigPlayback::accept(const bool otherBones)
{
  // The engine throws for a pose that is not finite, which would close the app.
  if (std::ranges::all_of(m_next, isFiniteBone))
  {
    m_pose.assign(m_next.begin(), m_next.end());
    return;
  }

  // The previous pose stays only if it was built for these bones.
  if (!otherBones)
  {
    return;
  }

  m_pose.resize(m_bones.size());

  for (std::size_t i = 0; i < m_bones.size(); ++i)
  {
    const auto rest = restOn(m_pose, i, m_bones[i].parent, m_bones[i].rest);
    m_pose[i] = isFiniteBone(rest) ? rest : vke::BoneTransform{};
  }
}
