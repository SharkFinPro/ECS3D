#include <gtest/gtest.h>

#include "animation/AnimationCodec.h"
#include "Base64.h"

#include <nlohmann/json.hpp>
#include <cmath>
#include <cstdint>
#include <limits>
#include <optional>
#include <string>
#include <vector>

using json = nlohmann::json;

namespace {
  Skeleton sampleSkeleton()
  {
    return *Skeleton::create({
      {.name = "hip", .parent = -1, .rest = {.translation = {0.1f, 1.3f, -2.7f}}},
      {.name = "knee", .parent = 0, .rest = {.rotation = glm::angleAxis(0.7f, glm::vec3(0.0f, 0.6f, 0.8f))}},
      {.name = "foot", .parent = 1, .rest = {.translation = {0.0f, -1.0f, 0.0f}, .scale = 0.3f}}
    });
  }

  // A full track of 40 samples, a constant one and one with a single channel.
  AnimationClip sampleClip()
  {
    AnimationClip clip{.name = "walk", .duration = 1.3f, .sampleRate = 30.0f, .tracks = {}};
    BoneTrack full{.bone = "hip", .rotations = {}, .translations = {}, .scales = {}};
    for (int i = 0; i < 40; ++i)
    {
      const auto t = static_cast<float>(i);
      const glm::vec3 axis = glm::normalize(glm::vec3(std::sin(t), std::cos(0.7f * t), 0.3f));
      full.rotations.push_back(glm::angleAxis(0.31f * t - 6.0f, axis));
      full.translations.emplace_back(0.1f * t, -1.0f / (t + 3.0f), 1000.7f);
      full.scales.push_back(t / 7.0f);
    }
    clip.tracks = {
      full,
      {.bone = "knee", .rotations = {full.rotations[5]}, .translations = {{0.1f, 0.2f, 0.3f}}, .scales = {0.9f}},
      {.bone = "foot", .rotations = {}, .translations = {}, .scales = {2.0f}}
    };
    return clip;
  }

  // One change to a valid body: the value at path is replaced, or erased when there is none.
  struct Breakage {
    const char* what;
    const char* path;
    std::optional<json> value;
  };

  json broken(json body, const Breakage& breakage)
  {
    const json::json_pointer path(breakage.path);
    if (breakage.value)
    {
      body[path] = *breakage.value;
    }
    else
    {
      body.at(path.parent_pointer()).erase(path.back());
    }

    return body;
  }

  template <typename Loader>
  void expectAllRefused(const json& valid, const std::vector<Breakage>& breakages, const Loader& load)
  {
    ASSERT_TRUE(load(valid, nullptr).has_value());

    for (const auto& breakage : breakages)
    {
      std::string problem;
      EXPECT_FALSE(load(broken(valid, breakage), &problem).has_value()) << breakage.what;
      EXPECT_FALSE(problem.empty()) << breakage.what;
    }
  }

  std::string zeroBytes(const std::size_t count)
  {
    return base64Encode(std::vector<uint8_t>(count, 0));
  }
}

TEST(AnimationCodec, SkeletonSurvivesARoundTrip)
{
  const Skeleton skeleton = sampleSkeleton();
  const auto read = skeletonFromJSON(json::parse(skeletonToJSON(skeleton).dump()));
  ASSERT_TRUE(read.has_value());

  ASSERT_EQ(read->getBones().size(), skeleton.getBones().size());
  for (std::size_t i = 0; i < skeleton.getBones().size(); ++i)
  {
    EXPECT_EQ(read->getBones()[i].name, skeleton.getBones()[i].name);
    EXPECT_EQ(read->getBones()[i].parent, skeleton.getBones()[i].parent);
    EXPECT_EQ(read->getBones()[i].rest, skeleton.getBones()[i].rest);
  }
}

TEST(AnimationCodec, ClipSurvivesARoundTrip)
{
  // A clip without events is written as it was before there were any.
  EXPECT_FALSE(clipToJSON(sampleClip()).contains("events"));

  AnimationClip clip = sampleClip();
  clip.events = {{"left", 0.1f}, {"right", 0.7f}};
  const std::string text = clipToJSON(clip).dump();
  std::string problem;
  const auto read = clipFromJSON(json::parse(text), &problem);
  ASSERT_TRUE(read.has_value()) << problem;

  EXPECT_EQ(read->name, clip.name);
  EXPECT_EQ(read->duration, clip.duration);
  EXPECT_EQ(read->sampleRate, clip.sampleRate);
  EXPECT_EQ(read->events, clip.events);
  ASSERT_EQ(read->tracks.size(), clip.tracks.size());
  for (std::size_t i = 0; i < clip.tracks.size(); ++i)
  {
    const BoneTrack& expected = clip.tracks[i];
    const BoneTrack& actual = read->tracks[i];
    EXPECT_EQ(actual.bone, expected.bone);
    EXPECT_EQ(actual.translations, expected.translations);
    EXPECT_EQ(actual.scales, expected.scales);
    ASSERT_EQ(actual.rotations.size(), expected.rotations.size());
    for (std::size_t s = 0; s < expected.rotations.size(); ++s)
    {
      for (int c = 0; c < 4; ++c)
      {
        EXPECT_NEAR(actual.rotations[s][c], expected.rotations[s][c], 1e-4f) << i << " " << s << " " << c;
      }
    }
  }

  EXPECT_EQ(clipToJSON(*read).dump(), text);
}

TEST(AnimationCodec, ChannelsWithoutSamplesAreLeftOut)
{
  const json track = clipToJSON(sampleClip())["tracks"][2];
  EXPECT_TRUE(track.contains("scales"));
  EXPECT_FALSE(track.contains("rotations"));
  EXPECT_FALSE(track.contains("translations"));
}

// Little-endian int16 in the order x, y, z, w.
TEST(AnimationCodec, RotationBytesArePinned)
{
  const glm::quat rotation(0.92736185f, 0.1f, -0.2f, 0.3f);   // w, x, y, z
  AnimationClip clip{.name = "", .duration = 0.0f, .sampleRate = 30.0f, .tracks = {}};
  clip.tracks = {{.bone = "hip", .rotations = {rotation}, .translations = {}, .scales = {}}};

  EXPECT_EQ(clipToJSON(clip)["tracks"][0]["rotations"], "zQxn5mYms3Y=");
}

TEST(AnimationCodec, WritesRotationsNearTheLengthToleranceSoThatTheyLoad)
{
  const std::vector<glm::quat> units = {{1.0f, 0.0f, 0.0f, 0.0f}, glm::angleAxis(2.0f, glm::vec3(0.48f, 0.6f, 0.64f))};
  AnimationClip clip{.name = "", .duration = 0.0f, .sampleRate = 30.0f, .tracks = {}};

  for (const glm::quat& unit : units)
  {
    for (const float length : {1.0049f, 0.9950f})
    {
      clip.tracks = {{.bone = "hip", .rotations = {unit * length}, .translations = {}, .scales = {}}};
      ASSERT_FALSE(clipProblem(clip).has_value()) << length;

      const json written = clipToJSON(clip);
      std::string problem;
      const auto read = clipFromJSON(written, &problem);
      ASSERT_TRUE(read.has_value()) << length << " " << problem;

      for (int c = 0; c < 4; ++c)
      {
        EXPECT_NEAR(read->tracks[0].rotations[0][c], unit[c], 1e-4f) << length << " " << c;
      }
      EXPECT_EQ(clipToJSON(*read), written) << length;
    }
  }
}

TEST(AnimationCodec, RewritingAReadRotationGivesTheSameText)
{
  // Just inside 1e-3 off unit length as given, and just outside it once quantized.
  std::vector<glm::quat> rotations = {{-0.24969342f, -0.87944359f, 0.40271503f, 0.05506221f}};   // w, x, y, z
  for (const glm::quat& unit : {glm::angleAxis(2.0f, glm::vec3(0.48f, 0.6f, 0.64f)),
                                glm::angleAxis(-0.9f, glm::vec3(0.36f, -0.8f, 0.48f))})
  {
    for (int i = 0; i < 200; ++i)
    {
      rotations.push_back(unit * (0.9950f + 0.0099f * static_cast<float>(i) / 199.0f));
    }
  }

  AnimationClip clip{.name = "", .duration = 0.0f, .sampleRate = 30.0f, .tracks = {}};
  for (std::size_t i = 0; i < rotations.size(); ++i)
  {
    clip.tracks = {{.bone = "hip", .rotations = {rotations[i]}, .translations = {}, .scales = {}}};
    ASSERT_FALSE(clipProblem(clip).has_value()) << i;

    const json written = clipToJSON(clip);
    const auto read = clipFromJSON(written);
    ASSERT_TRUE(read.has_value()) << i;
    EXPECT_EQ(clipToJSON(*read), written) << i;
  }
}

TEST(AnimationCodec, IgnoresUnknownKeys)
{
  json skeleton = skeletonToJSON(sampleSkeleton());
  skeleton["extra"] = 1;
  skeleton["bones"][0]["extra"] = "x";
  EXPECT_TRUE(skeletonFromJSON(skeleton).has_value());

  json clip = clipToJSON(sampleClip());
  clip["extra"] = nullptr;
  clip["tracks"][0]["extra"] = json::array();
  EXPECT_TRUE(clipFromJSON(clip).has_value());
}

TEST(AnimationCodec, RefusesMalformedSkeletons)
{
  const std::vector<Breakage> breakages = {
    {"body not an object", "", json::array()},
    {"body null", "", json()},
    {"wrong version", "/version", 2},
    {"fractional version", "/version", 1.0},
    {"version missing", "/version", std::nullopt},
    {"bones missing", "/bones", std::nullopt},
    {"bones not an array", "/bones", json::object()},
    {"no bones", "/bones", json::array()},
    {"bone not an object", "/bones/1", 3},
    {"name missing", "/bones/1/name", std::nullopt},
    {"name not a string", "/bones/1/name", 5},
    {"parent missing", "/bones/1/parent", std::nullopt},
    {"parent a string", "/bones/1/parent", "0"},
    {"parent fractional", "/bones/1/parent", 0.5},
    {"parent 70000", "/bones/1/parent", 70000},
    {"parent wraps int16", "/bones/1/parent", 65536},
    {"parent wraps int64", "/bones/0/parent", std::numeric_limits<uint64_t>::max()},
    {"parent -2", "/bones/1/parent", -2},
    {"parent very negative", "/bones/1/parent", std::numeric_limits<int64_t>::min()},
    {"bone before its parent", "/bones/0/parent", 1},
    {"rotation missing", "/bones/1/rotation", std::nullopt},
    {"rotation not an array", "/bones/1/rotation", 1},
    {"rotation too short", "/bones/1/rotation", json{0, 0, 1}},
    {"rotation element null", "/bones/1/rotation/0", json()},
    {"rotation 1e300", "/bones/1/rotation/0", 1e300},
    {"translation missing", "/bones/1/translation", std::nullopt},
    {"translation too long", "/bones/1/translation", json{0, 0, 0, 0}},
    {"translation element a bool", "/bones/1/translation/1", true},
    {"translation 1e300", "/bones/1/translation/1", 1e300},
    {"scale missing", "/bones/1/scale", std::nullopt},
    {"scale a string", "/bones/1/scale", "1"},
    {"scale 1e300", "/bones/1/scale", 1e300}
  };

  expectAllRefused(skeletonToJSON(sampleSkeleton()), breakages,
                   [](const json& body, std::string* problem) { return skeletonFromJSON(body, problem); });
}

TEST(AnimationCodec, RefusesMalformedClips)
{
  // Three samples fit the clip.
  AnimationClip clip{.name = "walk", .duration = 0.05f, .sampleRate = 30.0f, .tracks = {}};
  const glm::quat identity{1.0f, 0.0f, 0.0f, 0.0f};
  clip.tracks = {{.bone = "hip",
                  .rotations = {identity, identity, identity},
                  .translations = {glm::vec3(0.0f), glm::vec3(1.0f), glm::vec3(2.0f)},
                  .scales = {1.0f, 1.0f, 1.0f}}};
  clip.events = {{"step", 0.01f}};
  const json valid = clipToJSON(clip);
  const std::string rotations = valid["tracks"][0]["rotations"];

  // Three unit rotations but for x of the first, which is the lowest int16.
  std::vector<uint8_t> lowest(24, 0);
  lowest[1] = 0x80;
  for (const std::size_t high : {15, 23})
  {
    lowest[high - 1] = 0xFF;
    lowest[high] = 0x7F;
  }

  const std::vector<Breakage> breakages = {
    {"body not an object", "", 1},
    {"wrong version", "/version", 0},
    {"version a string", "/version", "1"},
    {"name missing", "/name", std::nullopt},
    {"name not a string", "/name", json::array()},
    {"duration missing", "/duration", std::nullopt},
    {"duration null", "/duration", json()},
    {"duration 1e300", "/duration", 1e300},
    {"duration negative", "/duration", -1},
    {"rate missing", "/sampleRate", std::nullopt},
    {"rate a string", "/sampleRate", "30"},
    {"rate 1e300", "/sampleRate", 1e300},
    {"tracks missing", "/tracks", std::nullopt},
    {"tracks not an array", "/tracks", json::object()},
    {"track not an object", "/tracks/0", "hip"},
    {"bone missing", "/tracks/0/bone", std::nullopt},
    {"bone not a string", "/tracks/0/bone", 0},
    {"rotations not a string", "/tracks/0/rotations", json::array()},
    {"translations null", "/tracks/0/translations", json()},
    {"scales not a string", "/tracks/0/scales", 1},
    {"bad base64", "/tracks/0/scales", "!!!!"},
    {"truncated base64", "/tracks/0/rotations", rotations.substr(0, rotations.size() - 1)},
    {"a rotation byte over", "/tracks/0/rotations", zeroBytes(25)},
    {"a translation byte short", "/tracks/0/translations", zeroBytes(35)},
    {"a scale byte over", "/tracks/0/scales", zeroBytes(13)},
    {"lowest int16", "/tracks/0/rotations", base64Encode(lowest)},
    {"a sample too few", "/tracks/0/scales", zeroBytes(8)},
    {"events not an array", "/events", json::object()},
    {"event not an object", "/events/0", "step"},
    {"event name missing", "/events/0/name", std::nullopt},
    {"event name not a string", "/events/0/name", 1},
    {"event time missing", "/events/0/time", std::nullopt},
    {"event time a string", "/events/0/time", "0"},
    {"event time 1e300", "/events/0/time", 1e300},
    {"event past the end", "/events/0/time", 1}
  };

  expectAllRefused(valid, breakages,
                   [](const json& body, std::string* problem) { return clipFromJSON(body, problem); });
}
