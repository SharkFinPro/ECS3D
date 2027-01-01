#include <gtest/gtest.h>

#include "animation/AnimationClip.h"

#include <functional>
#include <limits>
#include <utility>
#include <vector>

namespace {
  constexpr float notANumber = std::numeric_limits<float>::quiet_NaN();
  constexpr float infinity = std::numeric_limits<float>::infinity();

  const glm::quat identity{1.0f, 0.0f, 0.0f, 0.0f};

  // A duration of one and a half samples, so that exactly three samples fit.
  AnimationClip soundClip()
  {
    return {
      .name = "walk",
      .duration = 0.05f,
      .sampleRate = 30.0f,
      .tracks = {
        {.bone = "hip",
         .rotations = {identity, identity, identity},
         .translations = {glm::vec3(0.0f), glm::vec3(1.0f), glm::vec3(2.0f)},
         .scales = {1.0f, 0.0f, 1.0f}},
        {.bone = "knee", .rotations = {identity}, .translations = {}, .scales = {}}
      }
    };
  }
}

TEST(AnimationClip, SoundClipsHaveNoProblem)
{
  EXPECT_FALSE(clipProblem(soundClip()).has_value());

  auto unnamed = soundClip();
  unnamed.name.clear();
  EXPECT_FALSE(clipProblem(unnamed).has_value());
}

TEST(AnimationClip, RefusesClipsThatCannotBeUsed)
{
  const std::vector<std::pair<const char*, std::function<void(AnimationClip&)>>> breakages = {
    {"nan duration", [](auto& clip) { clip.duration = notANumber; }},
    {"infinite duration", [](auto& clip) { clip.duration = infinity; }},
    {"negative duration", [](auto& clip) { clip.tracks.clear(); clip.duration = -0.05f; }},
    {"nan rate", [](auto& clip) { clip.tracks.clear(); clip.sampleRate = notANumber; }},
    {"infinite rate", [](auto& clip) { clip.tracks.clear(); clip.sampleRate = infinity; }},
    {"zero rate", [](auto& clip) { clip.tracks.clear(); clip.sampleRate = 0.0f; }},
    {"negative rate", [](auto& clip) { clip.tracks.clear(); clip.sampleRate = -30.0f; }},
    {"empty bone name", [](auto& clip) { clip.tracks[1].bone.clear(); }},
    {"two tracks of one bone", [](auto& clip) { clip.tracks[1].bone = "hip"; }},
    {"long rotation", [](auto& clip) { clip.tracks[0].rotations[1].w = 1.01f; }},
    {"nan rotation", [](auto& clip) { clip.tracks[0].rotations[1].y = notANumber; }},
    {"nan translation", [](auto& clip) { clip.tracks[0].translations[2].z = notANumber; }},
    {"infinite scale", [](auto& clip) { clip.tracks[0].scales[1] = infinity; }},
    {"negative scale", [](auto& clip) { clip.tracks[0].scales[1] = -0.5f; }},
    {"a rotation too few", [](auto& clip) { clip.tracks[0].rotations.pop_back(); }},
    {"a rotation too many", [](auto& clip) { clip.tracks[0].rotations.push_back(identity); }},
    {"a translation too few", [](auto& clip) { clip.tracks[0].translations.pop_back(); }},
    {"a translation too many", [](auto& clip) { clip.tracks[0].translations.emplace_back(3.0f); }},
    {"a scale too few", [](auto& clip) { clip.tracks[0].scales.pop_back(); }},
    {"a scale too many", [](auto& clip) { clip.tracks[0].scales.push_back(1.0f); }}
  };

  for (const auto& [what, breakage] : breakages)
  {
    auto clip = soundClip();
    breakage(clip);
    EXPECT_TRUE(clipProblem(clip).has_value()) << what;
  }
}

TEST(AnimationClip, TakesAWholeNumberOfSamplesDespiteRounding)
{
  AnimationClip clip{.name = {}, .duration = 0.1f, .sampleRate = 30.0f, .tracks = {}};
  clip.tracks.push_back({.bone = "hip", .rotations = {}, .translations = {}, .scales = std::vector(4, 1.0f)});
  EXPECT_FALSE(clipProblem(clip).has_value());

  clip.tracks[0].scales.resize(3);
  EXPECT_TRUE(clipProblem(clip).has_value());
}
