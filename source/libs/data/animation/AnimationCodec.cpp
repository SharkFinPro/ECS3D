#include "AnimationCodec.h"
#include "../Base64.h"
#include <nlohmann/json.hpp>
#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <limits>
#include <utility>
#include <vector>

using json = nlohmann::json;

// The channels are stored as their samples lie in memory.
static_assert(std::endian::native == std::endian::little);
static_assert(sizeof(glm::vec3) == 3 * sizeof(float));

namespace {
  constexpr int formatVersion = 1;
  constexpr float rotationSteps = 32767.0f;

  // How far off 1 the squared length of a written rotation, as read, may be before it is normalized instead.
  constexpr float writtenLengthTolerance = 1e-3f;

  // x, y, z, w
  using QuantizedRotation = std::array<int16_t, 4>;
  static_assert(sizeof(QuantizedRotation) == 4 * sizeof(int16_t));

  template <typename Sample>
  std::string samplesToText(const std::vector<Sample>& samples)
  {
    return base64Encode({ reinterpret_cast<const uint8_t*>(samples.data()), samples.size() * sizeof(Sample) });
  }

  int16_t quantize(const float component)
  {
    return static_cast<int16_t>(std::lround(std::clamp(component, -1.0f, 1.0f) * rotationSteps));
  }

  // Not normalized, so that writing a clip that was read gives the same text; the sampler normalizes.
  glm::quat rotationFromSteps(const QuantizedRotation& steps)
  {
    const auto component = [&steps](const std::size_t i) { return static_cast<float>(steps[i]) / rotationSteps; };
    return glm::quat(component(3), component(0), component(1), component(2));
  }

  QuantizedRotation quantizeSteps(const glm::quat& rotation)
  {
    return { quantize(rotation.x), quantize(rotation.y), quantize(rotation.z), quantize(rotation.w) };
  }

  // Clamping and rounding could push a rotation near the length tolerance over it, and the reader would refuse it. What
  // will be read is what is tested, so that a rotation that was read is written as the same text.
  QuantizedRotation quantizeRotation(const glm::quat& rotation)
  {
    const QuantizedRotation steps = quantizeSteps(rotation);
    const glm::quat read = rotationFromSteps(steps);
    if (std::abs(glm::dot(read, read) - 1.0f) <= writtenLengthTolerance)
    {
      return steps;
    }

    return quantizeSteps(glm::normalize(rotation));
  }

  json trackToJSON(const BoneTrack& track)
  {
    json body = {{"bone", track.bone}};

    if (!track.rotations.empty())
    {
      std::vector<QuantizedRotation> rotations;
      rotations.reserve(track.rotations.size());
      for (const auto& rotation : track.rotations)
      {
        rotations.push_back(quantizeRotation(rotation));
      }
      body["rotations"] = samplesToText(rotations);
    }

    if (!track.translations.empty())
    {
      body["translations"] = samplesToText(track.translations);
    }

    if (!track.scales.empty())
    {
      body["scales"] = samplesToText(track.scales);
    }

    return body;
  }

  // Null when object is not an object or lacks the key.
  const json* member(const json& object, const char* key)
  {
    if (!object.is_object())
    {
      return nullptr;
    }

    const auto found = object.find(key);
    return found == object.end() ? nullptr : &*found;
  }

  bool hasCurrentVersion(const json& body)
  {
    const json* version = member(body, "version");
    return version && version->is_number_integer() && *version == formatVersion;
  }

  bool readString(const json* value, std::string& out)
  {
    if (!value || !value->is_string())
    {
      return false;
    }

    out = value->get<std::string>();
    return true;
  }

  bool readFloat(const json* value, float& out)
  {
    // Bounded as a double: narrowing a number outside the float range is undefined.
    if (!value || !value->is_number() ||
        !(std::abs(value->get<double>()) <= std::numeric_limits<float>::max()))
    {
      return false;
    }

    out = value->get<float>();
    return true;
  }

  template <std::size_t Count>
  bool readFloats(const json* value, std::array<float, Count>& out)
  {
    if (!value || !value->is_array() || value->size() != Count)
    {
      return false;
    }

    for (std::size_t i = 0; i < Count; ++i)
    {
      if (!readFloat(&(*value)[i], out[i]))
      {
        return false;
      }
    }

    return true;
  }

  bool readParent(const json* value, int16_t& out)
  {
    constexpr auto lowest = std::numeric_limits<int16_t>::min();
    constexpr auto highest = std::numeric_limits<int16_t>::max();

    // An unsigned number is tested as one, since a huge one wraps to a negative int64.
    if (!value || !value->is_number_integer() ||
        (value->is_number_unsigned() && value->get<uint64_t>() > static_cast<uint64_t>(highest)) ||
        value->get<int64_t>() < lowest || value->get<int64_t>() > highest)
    {
      return false;
    }

    out = value->get<int16_t>();
    return true;
  }

  bool readBone(const json& body, Bone& bone)
  {
    std::array<float, 4> rotation{};
    std::array<float, 3> translation{};
    if (!readString(member(body, "name"), bone.name) || !readParent(member(body, "parent"), bone.parent) ||
        !readFloats(member(body, "rotation"), rotation) || !readFloats(member(body, "translation"), translation) ||
        !readFloat(member(body, "scale"), bone.rest.scale))
    {
      return false;
    }

    bone.rest.rotation = glm::quat(rotation[3], rotation[0], rotation[1], rotation[2]);
    bone.rest.translation = { translation[0], translation[1], translation[2] };
    return true;
  }

  // A channel that is left out has no samples.
  template <typename Sample>
  bool readChannel(const json& track, const char* key, std::vector<Sample>& out)
  {
    const json* value = member(track, key);
    if (!value)
    {
      return true;
    }

    if (!value->is_string())
    {
      return false;
    }

    const auto bytes = base64Decode(value->get<std::string>());
    if (!bytes || bytes->size() % sizeof(Sample) != 0)
    {
      return false;
    }

    out.resize(bytes->size() / sizeof(Sample));
    if (!out.empty())
    {
      std::memcpy(out.data(), bytes->data(), bytes->size());
    }

    return true;
  }

  bool dequantize(const std::vector<QuantizedRotation>& quantized, std::vector<glm::quat>& out)
  {
    out.reserve(quantized.size());
    for (const auto& steps : quantized)
    {
      // The writer never makes the lowest int16.
      if (std::ranges::find(steps, std::numeric_limits<int16_t>::min()) != steps.end())
      {
        return false;
      }

      out.push_back(rotationFromSteps(steps));
    }

    return true;
  }

  bool readTrack(const json& body, BoneTrack& track)
  {
    std::vector<QuantizedRotation> rotations;
    return readString(member(body, "bone"), track.bone) && readChannel(body, "rotations", rotations) &&
           dequantize(rotations, track.rotations) && readChannel(body, "translations", track.translations) &&
           readChannel(body, "scales", track.scales);
  }

  std::nullopt_t refuse(std::string* problem, std::string why)
  {
    if (problem)
    {
      *problem = std::move(why);
    }

    return std::nullopt;
  }
}

json skeletonToJSON(const Skeleton& skeleton)
{
  json bones = json::array();
  for (const auto& [name, parent, rest] : skeleton.getBones())
  {
    bones.push_back({
      {"name", name},
      {"parent", parent},
      {"rotation", {rest.rotation.x, rest.rotation.y, rest.rotation.z, rest.rotation.w}},
      {"translation", {rest.translation.x, rest.translation.y, rest.translation.z}},
      {"scale", rest.scale}
    });
  }

  return {{"version", formatVersion}, {"bones", std::move(bones)}};
}

json clipToJSON(const AnimationClip& clip)
{
  json tracks = json::array();
  for (const auto& track : clip.tracks)
  {
    tracks.push_back(trackToJSON(track));
  }

  return {
    {"version", formatVersion},
    {"name", clip.name},
    {"duration", clip.duration},
    {"sampleRate", clip.sampleRate},
    {"tracks", std::move(tracks)}
  };
}

std::optional<Skeleton> skeletonFromJSON(const json& body, std::string* problem)
{
  const json* entries = member(body, "bones");
  if (!hasCurrentVersion(body) || !entries || !entries->is_array())
  {
    return refuse(problem, "not a version " + std::to_string(formatVersion) + " skeleton");
  }

  std::vector<Bone> bones;
  for (const auto& entry : *entries)
  {
    if (!readBone(entry, bones.emplace_back()))
    {
      return refuse(problem, "bone " + std::to_string(bones.size() - 1) + " has a missing or unusable value");
    }
  }

  return Skeleton::create(std::move(bones), problem);
}

std::optional<AnimationClip> clipFromJSON(const json& body, std::string* problem)
{
  AnimationClip clip;
  const json* tracks = member(body, "tracks");
  if (!hasCurrentVersion(body) || !readString(member(body, "name"), clip.name) ||
      !readFloat(member(body, "duration"), clip.duration) ||
      !readFloat(member(body, "sampleRate"), clip.sampleRate) || !tracks || !tracks->is_array())
  {
    return refuse(problem, "not a version " + std::to_string(formatVersion) + " clip");
  }

  for (const auto& entry : *tracks)
  {
    if (!readTrack(entry, clip.tracks.emplace_back()))
    {
      return refuse(problem, "track " + std::to_string(clip.tracks.size() - 1) + " has a missing or unusable value");
    }
  }

  if (auto found = clipProblem(clip))
  {
    return refuse(problem, std::move(*found));
  }

  return clip;
}
