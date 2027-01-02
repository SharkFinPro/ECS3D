#include <gtest/gtest.h>

#include "animation/RagdollCodec.h"

#include <glm/gtc/quaternion.hpp>
#include <nlohmann/json.hpp>
#include <string>
#include <vector>

using json = nlohmann::json;

namespace {
  // No field holds its default.
  RagdollDefinition sampleDefinition()
  {
    const RagdollShape box{.kind = RagdollShapeKind::Box, .center = {0.1f, -0.2f, 1.0f / 3.0f},
                           .rotation = glm::angleAxis(0.7f, glm::vec3(0.0f, 0.6f, 0.8f)),
                           .halfExtents = {0.2f, 0.3f, 0.7f}, .radius = 0.15f, .height = 0.55f};
    const RagdollJoint hinge{.kind = RagdollJointKind::Hinge, .axis = {0.0f, 0.6f, 0.8f}, .lowerLimit = -12.3f,
                             .upperLimit = 78.9f, .swingLimit = 33.3f, .damping = 0.1f};

    RagdollShape sphere = box;
    sphere.kind = RagdollShapeKind::Sphere;
    RagdollJoint fixed = hinge;
    fixed.kind = RagdollJointKind::Fixed;

    return {.bodies = {{.bone = "hip", .shape = box, .mass = 12.7f, .joint = hinge},
                       {.bone = "knee", .shape = sphere, .mass = 0.001f, .joint = fixed}}};
  }

  const std::vector<std::string> keys = {
    "/version", "/bodies", "/bodies/0/bone", "/bodies/0/mass", "/bodies/0/shape", "/bodies/0/joint",
    "/bodies/0/shape/kind", "/bodies/0/shape/center", "/bodies/0/shape/rotation", "/bodies/0/shape/halfExtents",
    "/bodies/0/shape/radius", "/bodies/0/shape/height", "/bodies/0/joint/kind", "/bodies/0/joint/axis",
    "/bodies/0/joint/lowerLimit", "/bodies/0/joint/upperLimit", "/bodies/0/joint/swingLimit",
    "/bodies/0/joint/damping"
  };

  void expectRefused(const json& body, const std::string& what)
  {
    std::string problem;
    EXPECT_FALSE(ragdollFromJSON(body, &problem).has_value()) << what;
    EXPECT_FALSE(problem.empty()) << what;
  }

  void expectRefusedWith(const std::string& path, const json& value)
  {
    json body = ragdollToJSON(sampleDefinition());
    body[json::json_pointer(path)] = value;
    expectRefused(body, path + " = " + value.dump());
  }
}

TEST(RagdollCodec, ReadsBackWhatItWrote)
{
  const RagdollDefinition definition = sampleDefinition();
  const std::string text = ragdollToJSON(definition).dump();

  std::string problem;
  const auto read = ragdollFromJSON(json::parse(text), &problem);

  ASSERT_TRUE(read.has_value()) << problem;
  EXPECT_EQ(*read, definition);
}

TEST(RagdollCodec, WritesTheDocumentedForm)
{
  const json body = ragdollToJSON(sampleDefinition());

  EXPECT_EQ(body.at("version"), 1);
  EXPECT_EQ(body.at(json::json_pointer("/bodies/0/shape/kind")), "box");
  EXPECT_EQ(body.at(json::json_pointer("/bodies/1/shape/kind")), "sphere");
  EXPECT_EQ(body.at(json::json_pointer("/bodies/0/joint/kind")), "hinge");
  EXPECT_EQ(body.at(json::json_pointer("/bodies/1/joint/kind")), "fixed");
  // x, y, z, w
  EXPECT_EQ(body.at(json::json_pointer("/bodies/0/shape/rotation/3")).get<float>(),
            sampleDefinition().bodies[0].shape.rotation.w);
}

TEST(RagdollCodec, WritesAndReadsACapsuleOnABallJoint)
{
  RagdollDefinition definition = sampleDefinition();
  definition.bodies[0].shape.kind = RagdollShapeKind::Capsule;
  definition.bodies[0].joint.kind = RagdollJointKind::Ball;

  const json body = ragdollToJSON(definition);
  EXPECT_EQ(body.at(json::json_pointer("/bodies/0/shape/kind")), "capsule");
  EXPECT_EQ(body.at(json::json_pointer("/bodies/0/joint/kind")), "ball");

  const auto read = ragdollFromJSON(body);
  ASSERT_TRUE(read.has_value());
  EXPECT_EQ(*read, definition);
}

TEST(RagdollCodec, RequiresEveryKey)
{
  const json valid = ragdollToJSON(sampleDefinition());
  ASSERT_TRUE(ragdollFromJSON(valid).has_value());

  for (const auto& key : keys)
  {
    const json::json_pointer path(key);
    json body = valid;
    body.at(path.parent_pointer()).erase(path.back());
    expectRefused(body, key);
  }
}

TEST(RagdollCodec, RefusesWrongTypes)
{
  const std::vector<json> values = {nullptr, true, json::object()};
  for (const auto& key : keys)
  {
    for (const auto& value : values)
    {
      expectRefusedWith(key, value);
    }
  }
}

TEST(RagdollCodec, RefusesNumbersOutsideTheFloatRange)
{
  const std::vector<std::string> numbers = {
    "/bodies/0/mass", "/bodies/0/shape/center/0", "/bodies/0/shape/rotation/0", "/bodies/0/shape/halfExtents/0",
    "/bodies/0/shape/radius", "/bodies/0/shape/height", "/bodies/0/joint/axis/0", "/bodies/0/joint/lowerLimit",
    "/bodies/0/joint/upperLimit", "/bodies/0/joint/swingLimit", "/bodies/0/joint/damping"
  };

  for (const auto& path : numbers)
  {
    expectRefusedWith(path, 1e300);
    expectRefusedWith(path, -1e300);
  }
}

TEST(RagdollCodec, RefusesArraysOfTheWrongLength)
{
  expectRefusedWith("/bodies/0/shape/center", json::array({0, 0}));
  expectRefusedWith("/bodies/0/shape/rotation", json::array({0, 0, 1}));
  expectRefusedWith("/bodies/0/shape/halfExtents", json::array({1, 1, 1, 1}));
  expectRefusedWith("/bodies/0/joint/axis", json::array());
}

TEST(RagdollCodec, RefusesAnythingThatIsNotADefinition)
{
  const std::vector<json> values = {nullptr, true, 5, "ragdoll", json::array(), json::object()};
  for (const auto& value : values)
  {
    expectRefused(value, value.dump());
    expectRefusedWith("/bodies/1", value);
  }
}

TEST(RagdollCodec, RefusesUnknownKinds)
{
  expectRefusedWith("/bodies/0/shape/kind", "cylinder");
  expectRefusedWith("/bodies/0/shape/kind", "Box");
  expectRefusedWith("/bodies/0/joint/kind", "slider");
}

TEST(RagdollCodec, RefusesAnotherVersion)
{
  expectRefusedWith("/version", 2);
  expectRefusedWith("/version", 1.0);
  expectRefusedWith("/version", "1");
}

TEST(RagdollCodec, RefusesWhatCannotBeUsed)
{
  json body = ragdollToJSON(sampleDefinition());
  body[json::json_pointer("/bodies/1/bone")] = "hip";

  std::string problem;
  EXPECT_FALSE(ragdollFromJSON(body, &problem).has_value());
  EXPECT_EQ(problem, "two bodies are on bone 'hip'");
  EXPECT_FALSE(ragdollFromJSON(body).has_value());
}

TEST(RagdollCodec, IgnoresKeysItDoesNotKnow)
{
  json body = ragdollToJSON(sampleDefinition());
  body["extra"] = 1;
  body[json::json_pointer("/bodies/0/extra")] = "x";
  body[json::json_pointer("/bodies/0/shape/extra")] = json::array();
  body[json::json_pointer("/bodies/0/joint/extra")] = nullptr;

  const auto read = ragdollFromJSON(body);

  ASSERT_TRUE(read.has_value());
  EXPECT_EQ(*read, sampleDefinition());
}
