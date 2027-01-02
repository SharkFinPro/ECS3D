#include <gtest/gtest.h>

#include "animation/Ragdoll.h"
#include "objects/components/RigidBody.h"

#include <cmath>
#include <functional>
#include <limits>
#include <string>
#include <vector>

namespace {
  // hip - spine - chest - {head, arm}, and a second root.
  Skeleton sampleSkeleton()
  {
    return *Skeleton::create({
      {.name = "hip", .parent = -1, .rest = {}},
      {.name = "spine", .parent = 0, .rest = {}},
      {.name = "chest", .parent = 1, .rest = {}},
      {.name = "head", .parent = 2, .rest = {}},
      {.name = "arm", .parent = 2, .rest = {}},
      {.name = "prop", .parent = -1, .rest = {}}
    });
  }

  RagdollDefinition definitionOn(const std::vector<std::string>& bones)
  {
    RagdollDefinition definition;
    for (const auto& bone : bones)
    {
      definition.bodies.push_back({.bone = bone, .shape = {}, .joint = {}});
    }
    return definition;
  }

  std::vector<RagdollBinding::Link> linksFor(const std::vector<std::string>& bones)
  {
    const RagdollBinding binding = bindRagdoll(definitionOn(bones), sampleSkeleton());
    return binding.links;
  }

  using Links = std::vector<RagdollBinding::Link>;

  struct Rule {
    const char* what;
    std::function<void(RagdollDefinition&)> breakIt;
    const char* message;
  };

  void expectProblem(const Rule& rule)
  {
    RagdollDefinition definition = definitionOn({"hip", "spine"});
    rule.breakIt(definition);

    const auto problem = ragdollProblem(definition);
    ASSERT_TRUE(problem.has_value()) << rule.what;
    EXPECT_NE(problem->find(rule.message), std::string::npos) << rule.what << ": " << *problem;
  }
}

TEST(RagdollBinding, SkipsABoneWithoutABody)
{
  EXPECT_EQ(linksFor({"hip", "chest"}), (Links{{0, -1}, {2, 0}}));
}

TEST(RagdollBinding, TakesAChildListedBeforeItsParent)
{
  EXPECT_EQ(linksFor({"head", "chest", "hip"}), (Links{{3, 1}, {2, 2}, {0, -1}}));
}

TEST(RagdollBinding, LeavesEveryRootWithoutAParent)
{
  EXPECT_EQ(linksFor({"hip", "prop", "spine"}), (Links{{0, -1}, {5, -1}, {1, 0}}));
}

TEST(RagdollBinding, IgnoresABoneTheSkeletonLacks)
{
  EXPECT_EQ(linksFor({"hip", "tail", "spine"}), (Links{{0, -1}, {-1, -1}, {1, 0}}));
}

TEST(RagdollBinding, GivesSiblingsTheSameParent)
{
  EXPECT_EQ(linksFor({"chest", "head", "arm"}), (Links{{2, -1}, {3, 0}, {4, 0}}));
}

TEST(RagdollProblem, FindsNoneInASoundDefinition)
{
  EXPECT_EQ(ragdollProblem(definitionOn({"hip", "spine"})), std::nullopt);
}

TEST(RagdollProblem, NamesEachBrokenRule)
{
  const std::vector<Rule> rules = {
    {"no bodies", [](RagdollDefinition& d) { d.bodies.clear(); }, "bodies"},
    {"no bone name", [](RagdollDefinition& d) { d.bodies[1].bone.clear(); }, "body 1 has no bone name"},
    {"same bone", [](RagdollDefinition& d) { d.bodies[1].bone = "hip"; }, "two bodies are on bone 'hip'"},
    {"long rotation", [](RagdollDefinition& d) { d.bodies[1].shape.rotation.w = 1.1f; }, "'spine' has a bad shape"},
    {"flat box", [](RagdollDefinition& d) { d.bodies[1].shape.halfExtents.y = 0.0f; }, "'spine' has half extents"},
    {"no radius", [](RagdollDefinition& d) { d.bodies[1].shape.radius = 0.0f; }, "'spine' has a radius"},
    {"negative height", [](RagdollDefinition& d) { d.bodies[1].shape.height = -1.0f; }, "'spine' has a radius"},
    {"light", [](RagdollDefinition& d) { d.bodies[1].mass = 0.0009f; }, "'spine' has a mass"},
    {"zero axis", [](RagdollDefinition& d) { d.bodies[1].joint.axis = glm::vec3(0.0f); }, "'spine' has a joint axis"},
    {"long axis", [](RagdollDefinition& d) { d.bodies[1].joint.axis.x = 1.1f; }, "'spine' has a joint axis"},
    {"low limit", [](RagdollDefinition& d) { d.bodies[1].joint.lowerLimit = -181.0f; }, "'spine' has joint limits"},
    {"high limit", [](RagdollDefinition& d) { d.bodies[1].joint.upperLimit = 181.0f; }, "'spine' has joint limits"},
    {"swapped limits", [](RagdollDefinition& d) { d.bodies[1].joint.lowerLimit = 46.0f; }, "'spine' has joint limits"},
    {"negative swing", [](RagdollDefinition& d) { d.bodies[1].joint.swingLimit = -1.0f; }, "'spine' has a swing"},
    {"wide swing", [](RagdollDefinition& d) { d.bodies[1].joint.swingLimit = 181.0f; }, "'spine' has a swing"},
    {"negative damping", [](RagdollDefinition& d) { d.bodies[1].joint.damping = -0.1f; }, "'spine' has a bad joint"},
    {"root body", [](RagdollDefinition& d) { d.bodies[0].joint.damping = -0.1f; }, "'hip' has a bad joint"}
  };

  for (const auto& rule : rules)
  {
    expectProblem(rule);
  }
}

TEST(RagdollProblem, RefusesEveryNonFiniteNumber)
{
  using Field = float& (*)(RagdollBody&);
  const std::vector<Field> fields = {
    [](RagdollBody& b) -> float& { return b.shape.center.x; },
    [](RagdollBody& b) -> float& { return b.shape.center.y; },
    [](RagdollBody& b) -> float& { return b.shape.center.z; },
    [](RagdollBody& b) -> float& { return b.shape.rotation.w; },
    [](RagdollBody& b) -> float& { return b.shape.rotation.x; },
    [](RagdollBody& b) -> float& { return b.shape.rotation.y; },
    [](RagdollBody& b) -> float& { return b.shape.rotation.z; },
    [](RagdollBody& b) -> float& { return b.shape.halfExtents.x; },
    [](RagdollBody& b) -> float& { return b.shape.halfExtents.y; },
    [](RagdollBody& b) -> float& { return b.shape.halfExtents.z; },
    [](RagdollBody& b) -> float& { return b.shape.radius; },
    [](RagdollBody& b) -> float& { return b.shape.height; },
    [](RagdollBody& b) -> float& { return b.mass; },
    [](RagdollBody& b) -> float& { return b.joint.axis.x; },
    [](RagdollBody& b) -> float& { return b.joint.axis.y; },
    [](RagdollBody& b) -> float& { return b.joint.axis.z; },
    [](RagdollBody& b) -> float& { return b.joint.lowerLimit; },
    [](RagdollBody& b) -> float& { return b.joint.upperLimit; },
    [](RagdollBody& b) -> float& { return b.joint.swingLimit; },
    [](RagdollBody& b) -> float& { return b.joint.damping; }
  };
  const std::vector<float> values = {std::numeric_limits<float>::quiet_NaN(), std::numeric_limits<float>::infinity(),
                                     -std::numeric_limits<float>::infinity()};

  for (std::size_t i = 0; i < fields.size(); ++i)
  {
    for (const float value : values)
    {
      RagdollDefinition definition = definitionOn({"hip"});
      fields[i](definition.bodies[0]) = value;
      EXPECT_TRUE(ragdollProblem(definition).has_value()) << "field " << i << " = " << value;
    }
  }
}

TEST(RagdollProblem, AcceptsTheBoundaryValues)
{
  RagdollDefinition definition = definitionOn({"hip", "spine"});
  definition.bodies[0].mass = RigidBody::minMass;
  definition.bodies[0].joint.lowerLimit = -180.0f;
  definition.bodies[0].joint.upperLimit = 180.0f;
  definition.bodies[0].joint.swingLimit = 180.0f;
  definition.bodies[1].joint.lowerLimit = 30.0f;
  definition.bodies[1].joint.upperLimit = 30.0f;
  definition.bodies[1].joint.swingLimit = 0.0f;
  definition.bodies[1].shape.radius = std::numeric_limits<float>::min();

  EXPECT_EQ(ragdollProblem(definition), std::nullopt);
}

TEST(RagdollProblem, TakesAsManyBodiesAsASkeletonHasBones)
{
  std::vector<std::string> bones;
  for (std::size_t i = 0; i < Skeleton::maxBones; ++i)
  {
    bones.push_back("bone" + std::to_string(i));
  }
  EXPECT_EQ(ragdollProblem(definitionOn(bones)), std::nullopt);

  bones.emplace_back("one more");
  EXPECT_TRUE(ragdollProblem(definitionOn(bones)).has_value());
}
