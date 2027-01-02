#ifndef ANIMATIONCLIP_H
#define ANIMATIONCLIP_H

#include <glm/vec3.hpp>
#include <glm/gtc/quaternion.hpp>
#include <cstddef>
#include <optional>
#include <string>
#include <vector>

// The samples of one bone. A channel holds no sample (the bone keeps its rest value), one (it never changes), or one
// for every sample time of the clip.
struct BoneTrack {
  std::string bone;
  std::vector<glm::quat> rotations;
  std::vector<glm::vec3> translations;
  std::vector<float> scales;
};

// Something that happens at a time in a clip, such as a footstep.
struct ClipEvent {
  std::string name;
  float time = 0.0f;                         // seconds

  bool operator==(const ClipEvent&) const = default;
};

// Sample i is at i / sampleRate, except the last, which is at duration, so the last interval may be shorter than the
// others. Importers write their samples at these times.
struct AnimationClip {
  static constexpr float defaultSampleRate = 30.0f;
  static constexpr std::size_t maxEvents = 64;
  static constexpr std::size_t maxEventNameBytes = 64;

  std::string name;
  float duration = 0.0f;                     // seconds
  float sampleRate = defaultSampleRate;      // samples per second
  std::vector<BoneTrack> tracks;
  std::vector<ClipEvent> events{};           // sorted by time
};

// Why the clip cannot be used, or nothing when it is sound.
[[nodiscard]] std::optional<std::string> clipProblem(const AnimationClip& clip);

#endif //ANIMATIONCLIP_H
