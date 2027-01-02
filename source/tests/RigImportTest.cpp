#include <gtest/gtest.h>

#include "RigImport.h"
#include "animation/AnimationCodec.h"
#include "assets/AssetRecordValidation.h"
#include <nlohmann/json.hpp>
#include <cstddef>
#include <stdexcept>
#include <string>
#include <vector>

namespace {
  const glm::quat identity{1.0f, 0.0f, 0.0f, 0.0f};
  const glm::quat quarterTurn{0.70710677f, 0.0f, 0.70710677f, 0.0f};

  vke::BoneTransform at(const float x)
  {
    return {.translation = {x, 0.0f, 0.0f}};
  }

  struct ReadRig {
    std::vector<vke::RigBone> bones;
    std::vector<vke::RigClip> clips;
    std::vector<std::string> warnings;
  };

  ImportedRig convert(const ReadRig& file)
  {
    return convertRig(file.bones, file.clips, file.warnings);
  }

  // hip -> knee -> foot, and a clip of three samples that moves no bone yet.
  ReadRig walker()
  {
    ReadRig file;
    file.bones = {
      {.name = "hip", .parent = -1, .rest = at(1.0f)},
      {.name = "knee", .parent = 0, .rest = {.rotation = quarterTurn, .translation = {2.0f, 0.0f, 0.0f}, .scale = 2.0f}},
      {.name = "foot", .parent = 1, .rest = at(3.0f)}
    };
    file.clips = {{.name = "walk", .duration = 0.0625f, .sampleRate = 32.0f, .tracks = {{}, {}, {}}}};

    return file;
  }

  vke::RigClip emptyClip(const std::string& name)
  {
    return {.name = name, .duration = 0.0f, .sampleRate = 30.0f, .tracks = {}};
  }

  std::vector<std::string> clipNames(const ImportedRig& rig)
  {
    std::vector<std::string> names;
    for (const auto& clip : rig.clips)
    {
      names.push_back(clip.name);
    }

    return names;
  }

  void expectUsable(const AnimationClip& clip)
  {
    EXPECT_FALSE(clipProblem(clip).has_value()) << clip.name;

    std::string problem;
    const auto read = clipFromJSON(nlohmann::json::parse(clipToJSON(clip).dump()), &problem);
    ASSERT_TRUE(read.has_value()) << problem;
    EXPECT_EQ(read->name, clip.name);
    EXPECT_EQ(read->tracks.size(), clip.tracks.size());
  }
}

TEST(RigImport, KeepsBonesInOrderWithTheirRestAndTheClipTimes)
{
  const auto rig = convert(walker());

  const auto& bones = rig.skeleton.getBones();
  ASSERT_EQ(bones.size(), 3u);
  EXPECT_EQ(bones[0].name, "hip");
  EXPECT_EQ(bones[1].name, "knee");
  EXPECT_EQ(bones[2].name, "foot");
  EXPECT_EQ(bones[0].parent, -1);
  EXPECT_EQ(bones[1].parent, 0);
  EXPECT_EQ(bones[2].parent, 1);
  EXPECT_EQ(bones[1].rest, (BoneTransform{quarterTurn, {2.0f, 0.0f, 0.0f}, 2.0f}));

  ASSERT_EQ(rig.clips.size(), 1u);
  EXPECT_EQ(rig.clips[0].name, "walk");
  EXPECT_FLOAT_EQ(rig.clips[0].duration, 0.0625f);
  EXPECT_FLOAT_EQ(rig.clips[0].sampleRate, 32.0f);
  EXPECT_TRUE(rig.clips[0].tracks.empty());
  EXPECT_TRUE(rig.warnings.empty());
  expectUsable(rig.clips[0]);
}

TEST(RigImport, CollapsesAConstantChannelAndKeepsAMovingOne)
{
  auto file = walker();
  // The rotation stays, once negated and once off unit length; the translation moves; the scale is the rest's.
  file.clips[0].tracks[0] = {
    {.rotation = quarterTurn, .translation = {0.0f, 0.0f, 0.0f}},
    {.rotation = -quarterTurn, .translation = {1.0f, 0.0f, 0.0f}},
    {.rotation = quarterTurn * 1.001f, .translation = {2.0f, 0.0f, 0.0f}}
  };

  const auto rig = convert(file);

  ASSERT_EQ(rig.clips.size(), 1u);
  ASSERT_EQ(rig.clips[0].tracks.size(), 1u);
  const auto& track = rig.clips[0].tracks[0];
  EXPECT_EQ(track.bone, "hip");
  EXPECT_EQ(track.rotations.size(), 1u);
  ASSERT_EQ(track.translations.size(), 3u);
  EXPECT_FLOAT_EQ(track.translations[2].x, 2.0f);
  EXPECT_EQ(track.scales.size(), 1u);
  expectUsable(rig.clips[0]);
}

TEST(RigImport, KeepsEverySampleOfAChangingRotationAndScale)
{
  const glm::quat halfTurn{0.0f, 0.0f, 1.0f, 0.0f};
  auto file = walker();
  file.clips[0].tracks[0] = {
    {.rotation = identity, .scale = 1.0f},
    {.rotation = quarterTurn, .scale = 2.0f},
    {.rotation = halfTurn, .scale = 3.0f}
  };

  const auto rig = convert(file);

  ASSERT_EQ(rig.clips.size(), 1u);
  ASSERT_EQ(rig.clips[0].tracks.size(), 1u);
  const auto& track = rig.clips[0].tracks[0];
  EXPECT_EQ(track.rotations, (std::vector<glm::quat>{identity, quarterTurn, halfTurn}));
  EXPECT_EQ(track.scales, (std::vector<float>{1.0f, 2.0f, 3.0f}));
  EXPECT_EQ(track.translations.size(), 1u);
  expectUsable(rig.clips[0]);
}

TEST(RigImport, NormalizesRotationsOffUnitLength)
{
  auto file = walker();
  file.clips[0].tracks[2] = {{.rotation = identity * 2.0f}};
  file.clips[0].duration = 0.0f;

  const auto rig = convert(file);

  ASSERT_EQ(rig.clips.size(), 1u);
  EXPECT_NEAR(rig.clips[0].tracks.at(0).rotations.at(0).w, 1.0f, 1e-6f);
}

TEST(RigImport, RenamesRepeatedBonesAndTheTrackFollowsItsOwn)
{
  auto file = walker();
  file.bones = {{.name = "arm"}, {.name = "arm", .parent = 0}, {.name = "arm_2", .parent = 0},
                {.name = "arm", .parent = 0}};
  file.clips[0].tracks = {{}, {at(5.0f)}, {}, {}};
  file.warnings = {"from the reader"};

  const auto rig = convert(file);

  const std::vector<std::string> names = {"arm", "arm_3", "arm_2", "arm_4"};
  EXPECT_EQ(rigBoneNames(file.bones), names);
  for (std::size_t i = 0; i < names.size(); ++i)
  {
    EXPECT_EQ(rig.skeleton.getBones().at(i).name, names[i]);
  }
  EXPECT_EQ(rig.clips.at(0).tracks.at(0).bone, "arm_3");

  ASSERT_EQ(rig.warnings.size(), 3u);
  EXPECT_EQ(rig.warnings[0], "from the reader");
  EXPECT_EQ(rig.warnings[1], "bone 'arm' is renamed to 'arm_3'");
  EXPECT_EQ(rig.warnings[2], "bone 'arm' is renamed to 'arm_4'");
}

TEST(RigImport, GivesClipsUniqueNamesThatFitAKey)
{
  constexpr std::size_t longest = maxAssetNameLength - 37;
  const std::string tooLong(longest + 10, 'a');
  // U+00E9 takes two bytes, the second of which would be the first cut off.
  const std::string multibyte = std::string(longest - 1, 'b') + "\xC3\xA9";

  auto file = walker();
  file.clips = {emptyClip("run"), emptyClip("run"), emptyClip(""), emptyClip("clip"), emptyClip(tooLong),
                emptyClip(tooLong), emptyClip(multibyte), emptyClip("bad\xFF")};

  const auto rig = convert(file);

  const std::vector<std::string> expected = {
    "run", "run_2", "clip", "clip_2", std::string(longest, 'a'), std::string(longest - 2, 'a') + "_2",
    std::string(longest - 1, 'b'), "bad\xEF\xBF\xBD"
  };
  EXPECT_EQ(clipNames(rig), expected);
  EXPECT_EQ(rig.warnings.size(), 7u);
  EXPECT_EQ(rig.warnings.at(0), "clip 'run' is renamed to 'run_2'");
  for (const auto& clip : rig.clips)
  {
    expectUsable(clip);
  }
}

TEST(RigImport, RefusesBonesThatCannotMakeASkeleton)
{
  auto mirrored = walker();
  mirrored.bones[1].rest.scale = -1.0f;
  EXPECT_THROW(static_cast<void>(convert(mirrored)), std::runtime_error);

  auto farParent = walker();
  farParent.bones[1].parent = 65536;
  EXPECT_THROW(static_cast<void>(convert(farParent)), std::runtime_error);
}

TEST(RigImport, LeavesOutAClipThatCannotBeUsed)
{
  auto file = walker();
  file.clips = {emptyClip("shrink"), emptyClip("stand")};
  file.clips[0].tracks = {{{.scale = -1.0f}}};
  file.clips[1].tracks = {{{.scale = 1.0f}}};

  const auto rig = convert(file);

  EXPECT_EQ(clipNames(rig), std::vector<std::string>{"stand"});
  ASSERT_EQ(rig.warnings.size(), 1u);
  EXPECT_NE(rig.warnings[0].find("clip 'shrink' is left out"), std::string::npos) << rig.warnings[0];
  expectUsable(rig.clips.at(0));
}
