#include "RigImport.h"
#include <assets/AssetRecordValidation.h>
#include <nlohmann/json.hpp>
#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <stdexcept>
#include <unordered_set>
#include <utility>

namespace {
  // A clip's registry key is "<skeleton uuid>/<name>".
  constexpr std::size_t clipKeyPrefixLength = 36 + 1;
  constexpr std::size_t maxClipNameLength = maxAssetNameLength - clipKeyPrefixLength;

  constexpr float sameSampleTolerance = 1e-5f;
  constexpr float unitTolerance = 1e-6f;

  // JSON refuses to write bytes that are not UTF-8, so they are replaced here.
  std::string validUtf8(const std::string& text)
  {
    const auto quoted = nlohmann::json(text).dump(-1, ' ', false, nlohmann::json::error_handler_t::replace);

    return nlohmann::json::parse(quoted).get<std::string>();
  }

  // Cuts valid UTF-8 between two characters.
  std::string cutToBytes(const std::string& text, std::size_t length)
  {
    if (text.size() <= length)
    {
      return text;
    }

    while (length > 0 && (static_cast<unsigned char>(text[length]) & 0xC0) == 0x80)
    {
      --length;
    }

    return text.substr(0, length);
  }

  // The first of a name keeps it. A later one gets a number that no name of the file has.
  std::vector<std::string> uniqueNames(std::vector<std::string> names, const std::size_t maxLength)
  {
    const std::unordered_set<std::string> present(names.begin(), names.end());
    std::unordered_set<std::string> taken;
    for (auto& name : names)
    {
      if (taken.insert(name).second)
      {
        continue;
      }

      std::string candidate;
      for (std::size_t number = 2; ; ++number)
      {
        const auto suffix = "_" + std::to_string(number);
        candidate = cutToBytes(name, maxLength - suffix.size()) + suffix;
        if (!present.contains(candidate) && taken.insert(candidate).second)
        {
          break;
        }
      }

      name = std::move(candidate);
    }

    return names;
  }

  std::vector<std::string> rigClipNames(const std::span<const vke::RigClip> clips)
  {
    std::vector<std::string> names;
    for (const auto& clip : clips)
    {
      names.push_back(clip.name.empty() ? "clip" : cutToBytes(validUtf8(clip.name), maxClipNameLength));
    }

    return uniqueNames(std::move(names), maxClipNameLength);
  }

  void warnIfRenamed(const std::string& kind, const std::string& from, const std::string& to,
                     std::vector<std::string>& warnings)
  {
    if (from != to)
    {
      warnings.push_back(kind + " '" + validUtf8(from) + "' is renamed to '" + to + "'");
    }
  }

  Skeleton convertSkeleton(const std::span<const vke::RigBone> source, const std::vector<std::string>& names)
  {
    std::vector<Bone> bones;
    for (std::size_t i = 0; i < source.size(); ++i)
    {
      // Clamped so that a parent out of range stays out of range once narrowed.
      const auto parent = std::clamp<int32_t>(source[i].parent, -2, static_cast<int32_t>(Skeleton::maxBones));
      const auto& rest = source[i].rest;

      bones.push_back({ .name = names[i], .parent = static_cast<int16_t>(parent),
                        .rest = { rest.rotation, rest.translation, rest.scale } });
    }

    std::string problem;
    auto skeleton = Skeleton::create(std::move(bones), &problem);
    if (!skeleton)
    {
      throw std::runtime_error(problem);
    }

    return std::move(*skeleton);
  }

  bool sameSample(const float a, const float b)
  {
    return std::abs(a - b) <= sameSampleTolerance;
  }

  bool sameSample(const glm::vec3& a, const glm::vec3& b)
  {
    return sameSample(a.x, b.x) && sameSample(a.y, b.y) && sameSample(a.z, b.z);
  }

  bool sameComponents(const glm::quat& a, const glm::quat& b)
  {
    return sameSample(a.w, b.w) && sameSample(a.x, b.x) && sameSample(a.y, b.y) && sameSample(a.z, b.z);
  }

  bool sameSample(const glm::quat& a, const glm::quat& b)
  {
    return sameComponents(a, b) || sameComponents(a, -b);
  }

  // One sample for a channel that never changes.
  template <typename Sample>
  void collapseConstant(std::vector<Sample>& samples)
  {
    if (!samples.empty() &&
        std::ranges::all_of(samples, [&](const Sample& sample) { return sameSample(sample, samples.front()); }))
    {
      samples.erase(samples.begin() + 1, samples.end());
    }
  }

  BoneTrack convertTrack(const std::string& bone, const std::vector<vke::BoneTransform>& samples)
  {
    BoneTrack track{ .bone = bone };
    for (const auto& sample : samples)
    {
      const bool offUnit = std::abs(glm::dot(sample.rotation, sample.rotation) - 1.0f) > unitTolerance;

      track.rotations.push_back(offUnit ? glm::normalize(sample.rotation) : sample.rotation);
      track.translations.push_back(sample.translation);
      track.scales.push_back(sample.scale);
    }

    collapseConstant(track.rotations);
    collapseConstant(track.translations);
    collapseConstant(track.scales);

    return track;
  }

  AnimationClip convertClip(const vke::RigClip& source, const std::string& name,
                            const std::vector<std::string>& boneNames)
  {
    AnimationClip clip{ .name = name, .duration = source.duration, .sampleRate = source.sampleRate };
    for (std::size_t bone = 0; bone < std::min(source.tracks.size(), boneNames.size()); ++bone)
    {
      if (!source.tracks[bone].empty())
      {
        clip.tracks.push_back(convertTrack(boneNames[bone], source.tracks[bone]));
      }
    }

    return clip;
  }

  void convertClips(const std::span<const vke::RigClip> clips, const std::vector<std::string>& boneNames,
                    ImportedRig& rig)
  {
    const auto names = rigClipNames(clips);
    for (std::size_t i = 0; i < clips.size(); ++i)
    {
      warnIfRenamed("clip", clips[i].name, names[i], rig.warnings);

      auto clip = convertClip(clips[i], names[i], boneNames);
      if (const auto problem = clipProblem(clip))
      {
        rig.warnings.push_back("clip '" + names[i] + "' is left out: " + *problem);
        continue;
      }

      rig.clips.push_back(std::move(clip));
    }
  }
}

ImportedRig convertRig(const std::span<const vke::RigBone> bones, const std::span<const vke::RigClip> clips,
                       const std::span<const std::string> readerWarnings)
{
  const auto names = rigBoneNames(bones);
  ImportedRig rig{ .skeleton = convertSkeleton(bones, names),
                   .warnings = { readerWarnings.begin(), readerWarnings.end() } };

  for (std::size_t i = 0; i < names.size(); ++i)
  {
    warnIfRenamed("bone", bones[i].name, names[i], rig.warnings);
  }

  convertClips(clips, names, rig);

  return rig;
}

std::vector<std::string> rigBoneNames(const std::span<const vke::RigBone> bones)
{
  std::vector<std::string> names;
  for (const auto& bone : bones)
  {
    names.push_back(validUtf8(bone.name));
  }

  return uniqueNames(std::move(names), std::string::npos);
}
