#include <gtest/gtest.h>

#include "ModelFileReferences.h"

#include <glm/glm.hpp>
#include <glm/gtc/matrix_transform.hpp>
#include <glm/gtc/quaternion.hpp>
#include <glm/gtc/type_ptr.hpp>
#include <nlohmann/json.hpp>

#include <algorithm>
#include <array>
#include <cmath>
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

  std::size_t widthOf(const nlohmann::json& document, const std::size_t index)
  {
    const auto type = list(document, "accessors").at(index).value("type", "");
    return type == "MAT4" ? 16 : type == "VEC4" ? 4 : type == "VEC3" ? 3 : 1;
  }

  // The tightly packed values of an accessor; Value must match its component type.
  template <typename Value>
  std::vector<Value> valuesOf(const nlohmann::json& document, const std::string& binary, const std::size_t index)
  {
    const auto accessor = list(document, "accessors").at(index);
    const auto view = list(document, "bufferViews").at(accessor.at("bufferView").get<std::size_t>());
    std::vector<Value> values(accessor.at("count").get<std::size_t>() * widthOf(document, index));
    const auto offset = view.value("byteOffset", std::size_t{0});
    const int componentType = sizeof(Value) == 1 ? 5121 : 5126;
    if (accessor.value("componentType", 0) != componentType || offset + values.size() * sizeof(Value) > binary.size())
    {
      ADD_FAILURE() << "accessor " << index << " has the wrong component type or overruns the binary chunk";
      return {};
    }
    std::memcpy(values.data(), binary.data() + offset, values.size() * sizeof(Value));
    return values;
  }

  void expectLoopCloses(const nlohmann::json& document, const std::string& binary, const nlohmann::json& animation)
  {
    const auto samplers = list(animation, "samplers");
    for (const auto& sampler : samplers)
    {
      const auto output = sampler.at("output").get<std::size_t>();
      const auto values = valuesOf<float>(document, binary, output);
      const auto width = widthOf(document, output);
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

  struct LocalPose {
    glm::vec3 translation{0.0f};
    glm::quat rotation{1.0f, 0.0f, 0.0f, 0.0f};
  };

  glm::vec3 vec3Of(const float* values)
  {
    return {values[0], values[1], values[2]};
  }

  // glTF stores x, y, z, w; glm's constructor takes w first.
  glm::quat quatOf(const float* values)
  {
    return {values[3], values[0], values[1], values[2]};
  }

  std::vector<LocalPose> restPose(const nlohmann::json& document)
  {
    std::vector<LocalPose> pose;
    const auto nodes = list(document, "nodes");
    for (const auto& node : nodes)
    {
      const auto t = node.value("translation", std::vector<float>{0.0f, 0.0f, 0.0f});
      const auto r = node.value("rotation", std::vector<float>{0.0f, 0.0f, 0.0f, 1.0f});
      pose.push_back({vec3Of(t.data()), quatOf(r.data())});
    }
    return pose;
  }

  void applyFirstKeys(const nlohmann::json& document, const std::string& binary, const nlohmann::json& animation,
                      std::vector<LocalPose>& pose)
  {
    const auto samplers = list(animation, "samplers");
    const auto channels = list(animation, "channels");
    for (const auto& channel : channels)
    {
      const auto output = samplers.at(channel.at("sampler").get<std::size_t>()).at("output").get<std::size_t>();
      const auto values = valuesOf<float>(document, binary, output);
      ASSERT_GE(values.size(), widthOf(document, output));
      auto& local = pose.at(channel.at("target").at("node").get<std::size_t>());
      if (channel.at("target").value("path", "") == "rotation")
      {
        local.rotation = quatOf(values.data());
      }
      else
      {
        local.translation = vec3Of(values.data());
      }
    }
  }

  void addWorld(const nlohmann::json& nodes, const std::vector<LocalPose>& pose, const std::size_t index,
                const glm::mat4& parent, std::map<std::string, glm::mat4>& world)
  {
    const auto world4 = parent * glm::translate(glm::mat4(1.0f), pose.at(index).translation) *
                        glm::mat4_cast(pose.at(index).rotation);
    world[nodes.at(index).value("name", "")] = world4;
    const auto children = list(nodes.at(index), "children");
    for (const auto& child : children)
    {
      addWorld(nodes, pose, child.get<std::size_t>(), world4, world);
    }
  }

  // Model-space transforms by bone name; node 0 is the root bone.
  std::map<std::string, glm::mat4> worldTransforms(const nlohmann::json& document, const std::vector<LocalPose>& pose)
  {
    std::map<std::string, glm::mat4> world;
    addWorld(list(document, "nodes"), pose, 0, glm::mat4(1.0f), world);
    return world;
  }

  void expectIdentity(const glm::mat4& matrix, const std::string& what)
  {
    for (int column = 0; column < 4; ++column)
    {
      for (int row = 0; row < 4; ++row)
      {
        EXPECT_NEAR(matrix[column][row], column == row ? 1.0f : 0.0f, 1e-4f) << what;
      }
    }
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
    // The skinned file has one more node, for its mesh.
    EXPECT_EQ(list(document, "nodes").size(), boneParents.size() + (file == "mannequin_skinned" ? 1u : 0u));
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

TEST(RiggedModelAssetsTest, SkinWeightsBlendAtMostOneNeighbor)
{
  const auto document = glbDocument("mannequin_skinned");
  const auto binary = glbBinary("mannequin_skinned");
  const auto meshes = list(document, "meshes");
  const auto attributes = meshes.at(0).at("primitives").at(0).at("attributes");
  const auto joints = valuesOf<std::uint8_t>(document, binary, attributes.at("JOINTS_0").get<std::size_t>());
  const auto weights = valuesOf<float>(document, binary, attributes.at("WEIGHTS_0").get<std::size_t>());

  ASSERT_FALSE(weights.empty());
  ASSERT_EQ(joints.size(), weights.size());
  for (std::size_t i = 0; i + 3 < weights.size(); i += 4)
  {
    EXPECT_NEAR(weights[i] + weights[i + 1] + weights[i + 2] + weights[i + 3], 1.0f, 1e-5f) << "vertex " << i / 4;
    EXPECT_LE(weights[i + 1], 0.45f + 1e-6f) << "vertex " << i / 4;
  }
  EXPECT_TRUE(std::ranges::all_of(joints, [](const auto joint) { return joint < boneParents.size(); }));
}

TEST(RiggedModelAssetsTest, InverseBindMatricesUndoTheRestPose)
{
  const auto document = glbDocument("mannequin_skinned");
  const auto skins = list(document, "skins");
  const auto nodes = list(document, "nodes");
  const auto world = worldTransforms(document, restPose(document));
  const auto joints = list(skins.at(0), "joints");
  const auto matrices = valuesOf<float>(document, glbBinary("mannequin_skinned"),
                                        skins.at(0).at("inverseBindMatrices").get<std::size_t>());

  ASSERT_EQ(matrices.size(), joints.size() * 16);
  for (std::size_t i = 0; i < joints.size(); ++i)
  {
    const auto name = nodes.at(joints.at(i).get<std::size_t>()).value("name", "");
    expectIdentity(glm::make_mat4(matrices.data() + i * 16) * world.at(name), name);
  }
}

TEST(RiggedModelAssetsTest, RestPoseIsAnAPoseWithItsLeftTowardPositiveX)
{
  const auto document = glbDocument("mannequin");
  const auto bones = boneNodes(document);
  const double half = glm::radians(35.0) / 2.0;
  expectSameValues(list(bones.at("left_upper_arm"), "rotation"), {0.0, 0.0, std::sin(half), std::cos(half)}, "left");
  expectSameValues(list(bones.at("right_upper_arm"), "rotation"), {0.0, 0.0, -std::sin(half), std::cos(half)},
                   "right");

  const auto world = worldTransforms(document, restPose(document));
  for (const auto& [name, transform] : world)
  {
    if (name.starts_with("left_"))
    {
      EXPECT_GT(transform[3].x, 0.0f) << name;
    }
    else if (name.starts_with("right_"))
    {
      EXPECT_LT(transform[3].x, 0.0f) << name;
    }
  }
}

TEST(RiggedModelAssetsTest, GaitsStartWithTheLeftFootTouchingDown)
{
  const auto document = glbDocument("mannequin");
  const auto binary = glbBinary("mannequin");
  const auto restHeight = worldTransforms(document, restPose(document)).at("left_foot")[3].y;
  const auto animations = list(document, "animations");
  int gaits = 0;
  for (const auto& animation : animations)
  {
    const auto name = animation.value("name", "");
    if (name != "walk" && name != "run")
    {
      continue;
    }
    ++gaits;
    auto pose = restPose(document);
    applyFirstKeys(document, binary, animation, pose);
    const auto world = worldTransforms(document, pose);
    const glm::vec3 left = world.at("left_foot")[3];
    const glm::vec3 right = world.at("right_foot")[3];
    EXPECT_GT(left.z, right.z) << name;
    EXPECT_NEAR(left.y, restHeight, 0.002f) << name;
    EXPECT_LE(left.y, right.y + 1e-5f) << name;
  }
  EXPECT_EQ(gaits, 2);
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
