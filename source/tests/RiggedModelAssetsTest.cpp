#include <gtest/gtest.h>

#include "ModelFileReferences.h"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <map>
#include <string>
#include <utility>
#include <vector>

namespace {
  constexpr std::uint32_t glbMagic = 0x46546C67;
  constexpr std::uint32_t jsonChunk = 0x4E4F534A;
  constexpr std::uint32_t binChunk = 0x004E4942;

  const std::array<std::string, 5> allFiles{"mannequin", "mannequin_coat", "mannequin_skinned", "mannequin_parts",
                                            "mannequin_clips"};

  // Bone name to parent name; the root has none.
  const std::map<std::string, std::string> boneParents{
    {"hips", ""},
    {"spine", "hips"},
    {"chest", "spine"},
    {"neck", "chest"},
    {"head", "neck"},
    {"left_shoulder", "chest"},
    {"left_upper_arm", "left_shoulder"},
    {"left_forearm", "left_upper_arm"},
    {"left_hand", "left_forearm"},
    {"left_thigh", "hips"},
    {"left_shin", "left_thigh"},
    {"left_foot", "left_shin"},
    {"right_shoulder", "chest"},
    {"right_upper_arm", "right_shoulder"},
    {"right_forearm", "right_upper_arm"},
    {"right_hand", "right_forearm"},
    {"right_thigh", "hips"},
    {"right_shin", "right_thigh"},
    {"right_foot", "right_shin"}};

  std::filesystem::path assetPath(const std::string& name)
  {
    return std::filesystem::path(ECS3D_SOURCE_DIR) / "source" / "tests" / "assets" / "animation" / (name + ".glb");
  }

  std::string fileBytes(const std::string& name)
  {
    const auto path = assetPath(name);
    std::ifstream file(path, std::ios::binary);
    EXPECT_TRUE(file.is_open()) << "cannot open " << path.string();
    return {std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>()};
  }

  std::uint32_t word(const std::string& bytes, const std::size_t offset)
  {
    std::uint32_t value = 0;
    if (offset + sizeof(value) <= bytes.size())
    {
      std::memcpy(&value, bytes.data() + offset, sizeof(value));
    }
    return value;
  }

  // The chunk starting at offset, or nothing when it is not of the expected type or overruns the file.
  std::string chunkAt(const std::string& bytes, const std::size_t offset, const std::uint32_t type)
  {
    const std::size_t length = word(bytes, offset);
    if (word(bytes, 0) != glbMagic || word(bytes, offset + 4) != type || offset + 8 + length > bytes.size())
    {
      ADD_FAILURE() << "not a .glb with the expected chunk";
      return {};
    }
    return bytes.substr(offset + 8, length);
  }

  nlohmann::json glbDocument(const std::string& name)
  {
    const auto text = chunkAt(fileBytes(name), 12, jsonChunk);
    auto document = nlohmann::json::parse(text, nullptr, false);
    if (document.is_discarded())
    {
      ADD_FAILURE() << name << " holds invalid JSON";
      return nlohmann::json::object();
    }
    return document;
  }

  std::string glbBinary(const std::string& name)
  {
    const auto bytes = fileBytes(name);
    return chunkAt(bytes, 20 + static_cast<std::size_t>(word(bytes, 12)), binChunk);
  }

  nlohmann::json list(const nlohmann::json& object, const std::string& key)
  {
    return object.value(key, nlohmann::json::array());
  }

  std::map<std::string, nlohmann::json> boneNodes(const nlohmann::json& document)
  {
    std::map<std::string, nlohmann::json> bones;
    const auto nodes = list(document, "nodes");
    for (const auto& node : nodes)
    {
      const auto name = node.value("name", "");
      if (boneParents.contains(name))
      {
        EXPECT_TRUE(bones.emplace(name, node).second) << name << " appears twice";
      }
    }
    return bones;
  }

  std::map<std::string, std::string> parentNames(const nlohmann::json& document)
  {
    const auto nodes = list(document, "nodes");
    std::map<std::string, std::string> parents;
    for (const auto& node : nodes)
    {
      const auto children = list(node, "children");
      for (const auto& child : children)
      {
        parents[nodes.at(child.get<std::size_t>()).value("name", "")] = node.value("name", "");
      }
    }
    return parents;
  }

  void expectSameValues(const nlohmann::json& actual, const nlohmann::json& expected, const std::string& what)
  {
    ASSERT_EQ(actual.size(), expected.size()) << what;
    for (std::size_t i = 0; i < expected.size(); ++i)
    {
      EXPECT_NEAR(actual.at(i).get<double>(), expected.at(i).get<double>(), 1e-5) << what;
    }
  }

  void expectAnimations(const nlohmann::json& document, const std::vector<std::pair<std::string, double>>& expected)
  {
    const auto animations = list(document, "animations");
    const auto accessors = list(document, "accessors");
    ASSERT_EQ(animations.size(), expected.size());
    for (std::size_t i = 0; i < expected.size(); ++i)
    {
      EXPECT_EQ(animations.at(i).value("name", ""), expected[i].first);
      const auto samplers = list(animations.at(i), "samplers");
      EXPECT_FALSE(samplers.empty());
      for (const auto& sampler : samplers)
      {
        const auto& input = accessors.at(sampler.at("input").get<std::size_t>());
        EXPECT_NEAR(input.at("max").at(0).get<double>(), expected[i].second, 1e-4) << expected[i].first;
      }
    }
  }

  void expectBoneChannels(const nlohmann::json& document, const nlohmann::json& animation)
  {
    const auto nodes = list(document, "nodes");
    const auto samplers = list(animation, "samplers");
    const auto channels = list(animation, "channels");
    EXPECT_FALSE(channels.empty());
    for (const auto& channel : channels)
    {
      const auto& target = channel.at("target");
      EXPECT_TRUE(boneParents.contains(nodes.at(target.at("node").get<std::size_t>()).value("name", "")));
      const auto path = target.value("path", "");
      EXPECT_TRUE(path == "rotation" || path == "translation") << path;
      EXPECT_EQ(samplers.at(channel.at("sampler").get<std::size_t>()).value("interpolation", ""), "LINEAR");
    }
  }

  std::vector<float> floatsOf(const nlohmann::json& document, const std::string& binary, const std::size_t index)
  {
    const auto accessor = list(document, "accessors").at(index);
    const auto view = list(document, "bufferViews").at(accessor.at("bufferView").get<std::size_t>());
    const std::size_t width = accessor.value("type", "") == "VEC4" ? 4 : 3;
    std::vector<float> values(accessor.at("count").get<std::size_t>() * width);
    const auto offset = view.value("byteOffset", std::size_t{0});
    if (offset + values.size() * sizeof(float) > binary.size())
    {
      ADD_FAILURE() << "accessor " << index << " overruns the binary chunk";
      return {};
    }
    std::memcpy(values.data(), binary.data() + offset, values.size() * sizeof(float));
    return values;
  }

  void expectLoopCloses(const nlohmann::json& document, const std::string& binary, const nlohmann::json& animation)
  {
    const auto samplers = list(animation, "samplers");
    for (const auto& sampler : samplers)
    {
      const auto output = sampler.at("output").get<std::size_t>();
      const auto values = floatsOf(document, binary, output);
      const auto width = list(document, "accessors").at(output).value("type", "") == "VEC4" ? 4u : 3u;
      ASSERT_GE(values.size(), 2u * width);
      for (std::size_t i = 0; i < width; ++i)
      {
        EXPECT_NEAR(values[i], values[values.size() - width + i], 1e-5f) << animation.value("name", "");
      }
    }
  }

  std::size_t primitiveCount(const nlohmann::json& document, const nlohmann::json& node)
  {
    if (!node.contains("mesh"))
    {
      return 0;
    }
    return list(list(document, "meshes").at(node.at("mesh").get<std::size_t>()), "primitives").size();
  }
}

TEST(RiggedModelAssetsTest, EveryFileHasTheSameBonesAtTheSameRestPose)
{
  const auto reference = boneNodes(glbDocument("mannequin"));
  ASSERT_EQ(reference.size(), boneParents.size());

  for (const auto& file : allFiles)
  {
    SCOPED_TRACE(file);
    const auto document = glbDocument(file);
    const auto bones = boneNodes(document);
    ASSERT_EQ(bones.size(), boneParents.size());
    auto parents = parentNames(document);
    for (const auto& [name, node] : bones)
    {
      EXPECT_EQ(parents[name], boneParents.at(name)) << name;
      expectSameValues(list(node, "translation"), list(reference.at(name), "translation"), name);
      expectSameValues(list(node, "rotation"), list(reference.at(name), "rotation"), name);
    }
  }
}

TEST(RiggedModelAssetsTest, NoFileNamesAnotherFile)
{
  for (const auto& file : allFiles)
  {
    const auto references = findModelFileReferences(assetPath(file));
    EXPECT_EQ(references.error, "") << file;
    EXPECT_TRUE(references.files.empty()) << file;
  }
}

TEST(RiggedModelAssetsTest, ClipsHaveTheirNamesAndDurations)
{
  expectAnimations(glbDocument("mannequin"), {{"idle", 2.0}, {"walk", 1.0}, {"run", 0.7}, {"wave", 1.5}});
  expectAnimations(glbDocument("mannequin_skinned"), {{"walk", 1.0}});
  expectAnimations(glbDocument("mannequin_clips"), {{"jump", 1.2}});
  expectAnimations(glbDocument("mannequin_coat"), {});
  expectAnimations(glbDocument("mannequin_parts"), {});
}

TEST(RiggedModelAssetsTest, ChannelsDriveBonesLinearly)
{
  for (const auto& file : allFiles)
  {
    SCOPED_TRACE(file);
    const auto document = glbDocument(file);
    const auto animations = list(document, "animations");
    for (const auto& animation : animations)
    {
      expectBoneChannels(document, animation);
    }
  }
}

TEST(RiggedModelAssetsTest, RigidFilesHaveAMeshOnEveryBone)
{
  const auto parts = glbDocument("mannequin_parts");
  const auto partBones = boneNodes(parts);
  for (const auto& file : {std::string("mannequin"), std::string("mannequin_parts"), std::string("mannequin_coat")})
  {
    SCOPED_TRACE(file);
    const auto document = glbDocument(file);
    EXPECT_FALSE(document.contains("skins"));
    const auto bones = boneNodes(document);
    ASSERT_EQ(bones.size(), partBones.size());
    for (const auto& [name, node] : bones)
    {
      const std::size_t coat = file == "mannequin_coat" && name == "hips" ? 1 : 0;
      EXPECT_GE(primitiveCount(document, node), 1u) << name;
      EXPECT_EQ(primitiveCount(document, node), primitiveCount(parts, partBones.at(name)) + coat) << name;
    }
  }
}

TEST(RiggedModelAssetsTest, SkinnedFileBindsOneMeshToEveryBone)
{
  const auto document = glbDocument("mannequin_skinned");
  const auto skins = list(document, "skins");
  const auto meshes = list(document, "meshes");
  const auto nodes = list(document, "nodes");
  ASSERT_EQ(skins.size(), 1u);
  ASSERT_EQ(meshes.size(), 1u);

  std::vector<std::string> joints;
  const auto indices = list(skins.at(0), "joints");
  for (const auto& joint : indices)
  {
    joints.push_back(nodes.at(joint.get<std::size_t>()).value("name", ""));
  }
  std::ranges::sort(joints);
  std::vector<std::string> expected;
  for (const auto& [name, parent] : boneParents)
  {
    expected.push_back(name);
  }
  EXPECT_EQ(joints, expected);

  const auto accessors = list(document, "accessors");
  const auto& inverseBinds = accessors.at(skins.at(0).at("inverseBindMatrices").get<std::size_t>());
  EXPECT_EQ(inverseBinds.value("type", ""), "MAT4");
  EXPECT_EQ(inverseBinds.value("count", std::size_t{0}), joints.size());

  const auto primitives = list(meshes.at(0), "primitives");
  ASSERT_EQ(primitives.size(), 1u);
  EXPECT_TRUE(primitives.at(0).at("attributes").contains("JOINTS_0"));
  EXPECT_TRUE(primitives.at(0).at("attributes").contains("WEIGHTS_0"));
  EXPECT_EQ(std::ranges::count_if(nodes, [](const auto& node) {
    return node.value("mesh", -1) == 0 && node.value("skin", -1) == 0;
  }), 1);
}

TEST(RiggedModelAssetsTest, ClipsFileHasNoMeshes)
{
  const auto document = glbDocument("mannequin_clips");
  EXPECT_FALSE(document.contains("meshes"));
  EXPECT_FALSE(document.contains("skins"));
  EXPECT_EQ(boneNodes(document).size(), boneParents.size());
}

TEST(RiggedModelAssetsTest, LoopingClipsEndWhereTheyStart)
{
  for (const auto& file : {std::string("mannequin"), std::string("mannequin_skinned")})
  {
    SCOPED_TRACE(file);
    const auto document = glbDocument(file);
    const auto binary = glbBinary(file);
    const auto animations = list(document, "animations");
    EXPECT_FALSE(animations.empty());
    for (const auto& animation : animations)
    {
      const auto name = animation.value("name", "");
      if (name == "idle" || name == "walk" || name == "run")
      {
        expectLoopCloses(document, binary, animation);
      }
    }
  }
}
