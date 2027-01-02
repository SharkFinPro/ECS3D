#include <gtest/gtest.h>

#include "animation/PoseMath.h"
#include "animation/RagdollStarter.h"
#include "objects/components/RigidBody.h"

#include <glm/geometric.hpp>
#include <glm/gtc/quaternion.hpp>
#include <glm/trigonometric.hpp>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <optional>
#include <random>
#include <string>
#include <utility>
#include <vector>

namespace {
  constexpr float tolerance = 1e-4f;
  const glm::vec3 up{0.0f, 1.0f, 0.0f};

  void expectNear(const glm::vec3& actual, const glm::vec3& expected, const std::string& what)
  {
    EXPECT_NEAR(actual.x, expected.x, tolerance) << what;
    EXPECT_NEAR(actual.y, expected.y, tolerance) << what;
    EXPECT_NEAR(actual.z, expected.z, tolerance) << what;
  }

  Bone bone(const std::string& name, const int parent, const glm::vec3& translation, const float scale = 1.0f)
  {
    return {name, static_cast<int16_t>(parent), {.translation = translation, .scale = scale}};
  }

  Skeleton skeletonOf(std::vector<Bone> bones)
  {
    std::string problem;
    auto skeleton = Skeleton::create(std::move(bones), &problem);
    EXPECT_TRUE(skeleton.has_value()) << problem;

    return skeleton ? *skeleton : *Skeleton::create({bone("unusable", -1, {})});
  }

  int addBone(std::vector<Bone>& bones, const std::string& name, const int parent, const glm::vec3& translation)
  {
    bones.push_back(bone(name, parent, translation));

    return static_cast<int>(bones.size()) - 1;
  }

  void addArm(std::vector<Bone>& bones, const std::string& side, const float sign, const int chest)
  {
    const int shoulder = addBone(bones, side + "_shoulder", chest, {sign * 0.05f, 0.22f, 0.0f});
    const int upperArm = addBone(bones, side + "_upper_arm", shoulder, {sign * 0.13f, 0.0f, 0.0f});
    bones.back().rest.rotation = glm::angleAxis(glm::radians(sign * 35.0f), glm::vec3(0.0f, 0.0f, 1.0f));
    const int forearm = addBone(bones, side + "_forearm", upperArm, {0.0f, -0.28f, 0.0f});
    addBone(bones, side + "_hand", forearm, {0.0f, -0.25f, 0.0f});
  }

  void addLeg(std::vector<Bone>& bones, const std::string& side, const float sign, const int hips)
  {
    const int thigh = addBone(bones, side + "_thigh", hips, {sign * 0.1f, 0.0f, 0.0f});
    const int shin = addBone(bones, side + "_shin", thigh, {0.0f, -0.42f, 0.0f});
    addBone(bones, side + "_foot", shin, {0.0f, -0.42f, 0.0f});
  }

  // The proportions of assets/animation/mannequin.glb.
  std::vector<Bone> mannequin()
  {
    std::vector<Bone> bones;
    const int hips = addBone(bones, "hips", -1, {0.0f, 0.94f, 0.0f});
    const int spine = addBone(bones, "spine", hips, {0.0f, 0.1f, 0.0f});
    const int chest = addBone(bones, "chest", spine, {0.0f, 0.16f, 0.0f});
    const int neck = addBone(bones, "neck", chest, {0.0f, 0.28f, 0.0f});
    addBone(bones, "head", neck, {0.0f, 0.08f, 0.0f});
    addArm(bones, "left", 1.0f, chest);
    addArm(bones, "right", -1.0f, chest);
    addLeg(bones, "left", 1.0f, hips);
    addLeg(bones, "right", -1.0f, hips);

    return bones;
  }

  std::vector<BoneTransform> modelPose(const Skeleton& skeleton)
  {
    Pose rest;
    for (const auto& each : skeleton.getBones())
    {
      rest.push_back(each.rest);
    }
    std::vector<BoneTransform> model;
    resolveModelPose(skeleton, rest, model);

    return model;
  }

  glm::vec3 modelPosition(const std::vector<Bone>& bones, const std::string& name)
  {
    const auto skeleton = skeletonOf(bones);

    return modelPose(skeleton).at(static_cast<std::size_t>(skeleton.findBone(name))).translation;
  }

  // One side of an Unreal-style arm, with its twist bones and fingers.
  void addUeArm(std::vector<Bone>& bones, const std::string& side, const float sign, const int chest)
  {
    const int clavicle = addBone(bones, "clavicle" + side, chest, {sign * 0.04f, 0.12f, 0.0f});
    const int upperArm = addBone(bones, "upperarm" + side, clavicle, {sign * 0.15f, 0.0f, 0.0f});
    bones.back().rest.rotation = glm::angleAxis(glm::radians(sign * 35.0f), glm::vec3(0.0f, 0.0f, 1.0f));
    const int lowerArm = addBone(bones, "lowerarm" + side, upperArm, {0.0f, -0.28f, 0.0f});
    addBone(bones, "upperarm_twist" + side, upperArm, {0.0f, -0.14f, 0.0f});
    const int hand = addBone(bones, "hand" + side, lowerArm, {0.0f, -0.26f, 0.0f});
    addBone(bones, "lowerarm_twist" + side, lowerArm, {0.0f, -0.13f, 0.0f});
    for (const float x : {-0.03f, -0.01f, 0.01f, 0.03f})
    {
      const std::string name = "finger" + std::to_string(bones.size());
      const int first = addBone(bones, name + "_01" + side, hand, {x, -0.09f, 0.0f});
      const int second = addBone(bones, name + "_02" + side, first, {0.0f, -0.035f, 0.0f});
      addBone(bones, name + "_03" + side, second, {0.0f, -0.025f, 0.0f});
    }
  }

  void addUeLeg(std::vector<Bone>& bones, const std::string& side, const float sign, const int pelvis)
  {
    const int thigh = addBone(bones, "thigh" + side, pelvis, {sign * 0.1f, -0.04f, 0.0f});
    const int calf = addBone(bones, "calf" + side, thigh, {0.0f, -0.45f, 0.0f});
    addBone(bones, "thigh_twist" + side, thigh, {0.0f, -0.22f, 0.0f});
    const int foot = addBone(bones, "foot" + side, calf, {0.0f, -0.43f, 0.0f});
    addBone(bones, "ball" + side, foot, {0.0f, -0.06f, 0.13f});
  }

  // A 1.76 m rig whose inverse kinematics bones come last, each on the floor root, a foot or a hand.
  std::vector<Bone> unrealRig()
  {
    std::vector<Bone> bones;
    const int root = addBone(bones, "root", -1, {});
    const int pelvis = addBone(bones, "pelvis", root, {0.0f, 1.0f, 0.0f});
    int spine = pelvis;
    const float segments[] = {0.05f, 0.06f, 0.07f, 0.07f, 0.13f};
    for (int i = 0; i < 5; ++i)
    {
      spine = addBone(bones, "spine_0" + std::to_string(i + 1), spine, {0.0f, segments[i], 0.0f});
    }
    const int neck = addBone(bones, "neck", spine, {0.0f, 0.2f, 0.0f});
    addBone(bones, "head", neck, {0.0f, 0.18f, 0.0f});
    addUeArm(bones, "_l", 1.0f, spine);
    addUeArm(bones, "_r", -1.0f, spine);
    addUeLeg(bones, "_l", 1.0f, pelvis);
    addUeLeg(bones, "_r", -1.0f, pelvis);

    const glm::vec3 leftFoot = modelPosition(bones, "foot_l");
    const glm::vec3 rightFoot = modelPosition(bones, "foot_r");
    const glm::vec3 leftHand = modelPosition(bones, "hand_l");
    const glm::vec3 rightHand = modelPosition(bones, "hand_r");
    const int feet = addBone(bones, "ik_foot_root", root, {});
    addBone(bones, "ik_foot_l", feet, leftFoot);
    addBone(bones, "ik_foot_r", feet, rightFoot);
    const int hands = addBone(bones, "ik_hand_root", root, {});
    const int gun = addBone(bones, "ik_hand_gun", hands, rightHand);
    addBone(bones, "ik_hand_l", gun, leftHand - rightHand);
    addBone(bones, "ik_hand_r", gun, {});

    return bones;
  }

  const RagdollBody* bodyOn(const RagdollDefinition& definition, const std::string& name)
  {
    const auto found = std::ranges::find(definition.bodies, name, &RagdollBody::bone);

    return found == definition.bodies.end() ? nullptr : &*found;
  }

  std::vector<std::string> boneNames(const RagdollDefinition& definition)
  {
    std::vector<std::string> names;
    for (const auto& body : definition.bodies)
    {
      names.push_back(body.bone);
    }

    return names;
  }

  float massOf(const RagdollDefinition& definition)
  {
    float mass = 0.0f;
    for (const auto& body : definition.bodies)
    {
      mass += body.mass;
    }

    return mass;
  }

  std::string problemOf(const RagdollDefinition& definition)
  {
    return ragdollProblem(definition).value_or("");
  }

  // A shape and its joint axis, placed in model space.
  struct Placed {
    glm::vec3 center{0.0f};
    glm::vec3 direction{0.0f};   // the shape's local +Y
    glm::vec3 halfExtents{0.0f};
    glm::vec3 axis{0.0f};
    float radius = 0.0f;
    float height = 0.0f;
  };

  Placed place(const RagdollBody& body, const Skeleton& skeleton)
  {
    const int index = skeleton.findBone(body.bone);
    EXPECT_GE(index, 0) << body.bone;
    const BoneTransform model = modelPose(skeleton).at(static_cast<std::size_t>(std::max(index, 0)));
    const auto& shape = body.shape;

    return {
      .center = model.translation + model.rotation * (model.scale * shape.center),
      .direction = model.rotation * (shape.rotation * up),
      .halfExtents = model.scale * shape.halfExtents,
      .axis = model.rotation * body.joint.axis,
      .radius = model.scale * shape.radius,
      .height = model.scale * shape.height
    };
  }

  void expectSamePlace(const RagdollBody& actual, const Skeleton& actualSkeleton, const RagdollBody& expected,
                       const Skeleton& expectedSkeleton)
  {
    const auto a = place(actual, actualSkeleton);
    const auto b = place(expected, expectedSkeleton);
    const auto& name = expected.bone;
    ASSERT_EQ(actual.shape.kind, expected.shape.kind) << name;
    expectNear(a.center, b.center, name);
    expectNear(a.axis, b.axis, name);
    EXPECT_NEAR(actual.mass, expected.mass, 1e-3f) << name;

    if (expected.shape.kind == RagdollShapeKind::Box)
    {
      expectNear(a.halfExtents, b.halfExtents, name);
      return;
    }

    EXPECT_NEAR(a.radius, b.radius, tolerance) << name;
    if (expected.shape.kind == RagdollShapeKind::Capsule)
    {
      expectNear(a.direction, b.direction, name);
      EXPECT_NEAR(a.height, b.height, tolerance) << name;
    }
  }

  std::vector<Bone> chain(const int count, const float step)
  {
    std::vector<Bone> bones;
    for (int i = 0; i < count; ++i)
    {
      addBone(bones, "link" + std::to_string(i), i - 1, {step, 0.0f, 0.0f});
    }

    return bones;
  }

  float randomBetween(std::mt19937& random, const float lowest, const float highest)
  {
    return lowest + (highest - lowest) * (static_cast<float>(random() % 10001) / 10000.0f);
  }

  float randomScale(std::mt19937& random)
  {
    switch (random() % 16)
    {
      case 0: return 100.0f;
      case 1: return 0.01f;
      case 2: return 1e-30f;
      case 3: return 1e30f;
      default: return 1.0f;
    }
  }

  glm::vec3 randomOffset(std::mt19937& random)
  {
    const float reach = random() % 32 == 0 ? 1e37f : 1.0f;
    switch (random() % 6)
    {
      case 0: return glm::vec3(0.0f);
      case 1: return {0.0f, -reach, 0.0f};
      case 2: return {0.0f, 1e-42f, 0.0f};
      default:
      {
        const float x = randomBetween(random, -reach, reach);
        const float y = randomBetween(random, -reach, reach);
        const float z = randomBetween(random, -reach, reach);

        return {x, y, z};
      }
    }
  }

  std::vector<Bone> randomBones(std::mt19937& random)
  {
    const int count = 1 + static_cast<int>(random() % 30);
    const bool wild = random() % 2 == 0;
    std::vector<Bone> bones;
    for (int i = 0; i < count; ++i)
    {
      const int parent = static_cast<int>(random() % static_cast<unsigned>(i + 1)) - 1;
      const glm::vec3 offset = randomOffset(random);
      addBone(bones, "bone" + std::to_string(i), parent, wild ? offset : glm::clamp(offset, -1.0f, 1.0f));
      bones.back().rest.scale = wild ? randomScale(random) : 1.0f;
      const float angle = randomBetween(random, -3.14f, 3.14f);
      bones.back().rest.rotation = glm::angleAxis(angle, glm::vec3(0.6f, 0.0f, 0.8f));
    }

    return bones;
  }
}

TEST(RagdollStarterTest, AMannequinGetsABodyOnEveryBone)
{
  const auto skeleton = skeletonOf(mannequin());
  const auto definition = starterRagdoll(skeleton);

  EXPECT_EQ(problemOf(definition), "");
  ASSERT_EQ(definition.bodies.size(), skeleton.getBones().size());

  const auto binding = bindRagdoll(definition, skeleton);
  for (std::size_t i = 0; i < binding.links.size(); ++i)
  {
    const auto& [index, parentBody] = binding.links[i];
    ASSERT_GE(index, 0);
    const int parent = skeleton.getBones()[static_cast<std::size_t>(index)].parent;
    const int parentBone = parentBody < 0 ? -1 : binding.links[static_cast<std::size_t>(parentBody)].bone;
    EXPECT_EQ(parentBone, parent) << definition.bodies[i].bone;
  }

  ASSERT_NE(bodyOn(definition, "hips"), nullptr);
  ASSERT_NE(bodyOn(definition, "chest"), nullptr);
  EXPECT_EQ(bodyOn(definition, "hips")->shape.kind, RagdollShapeKind::Box);
  EXPECT_EQ(bodyOn(definition, "chest")->shape.kind, RagdollShapeKind::Box);
  EXPECT_NEAR(massOf(definition), 70.0f, 1e-3f);
}

TEST(RagdollStarterTest, NoBodyFarOutweighsTheOneItIsJointedTo)
{
  const auto skeleton = skeletonOf(mannequin());
  const auto definition = starterRagdoll(skeleton);
  const auto binding = bindRagdoll(definition, skeleton);

  int joints = 0;
  for (std::size_t i = 0; i < definition.bodies.size(); ++i)
  {
    const int parent = binding.links[i].parentBody;
    if (parent < 0)
    {
      continue;
    }

    ++joints;
    const float mass = definition.bodies[i].mass;
    const float above = definition.bodies[static_cast<std::size_t>(parent)].mass;
    EXPECT_LE(std::max(mass, above) / std::min(mass, above), 10.0f) << definition.bodies[i].bone;
  }

  EXPECT_EQ(joints, 18);
  EXPECT_NEAR(massOf(definition), 70.0f, 1e-3f);
}

TEST(RagdollStarterTest, EqualBonesGetEqualMasses)
{
  const auto definition = starterRagdoll(skeletonOf(chain(6, 0.3f)));

  // The last body is the sphere on the end of the chain.
  ASSERT_EQ(definition.bodies.size(), 6u);
  for (std::size_t i = 1; i + 1 < definition.bodies.size(); ++i)
  {
    EXPECT_NEAR(definition.bodies[i].mass, definition.bodies.front().mass, 1e-3f) << i;
  }
  EXPECT_NEAR(massOf(definition), 70.0f, 1e-3f);
}

TEST(RagdollStarterTest, ABallJointStartsWithTheSameLimitsEverywhere)
{
  const auto definition = starterRagdoll(skeletonOf(mannequin()));

  for (const auto& body : definition.bodies)
  {
    EXPECT_EQ(body.joint.kind, RagdollJointKind::Ball) << body.bone;
    EXPECT_FLOAT_EQ(body.joint.lowerLimit, -20.0f) << body.bone;
    EXPECT_FLOAT_EQ(body.joint.upperLimit, 20.0f) << body.bone;
    EXPECT_FLOAT_EQ(body.joint.swingLimit, 45.0f) << body.bone;
    EXPECT_FLOAT_EQ(body.joint.damping, 0.0f) << body.bone;
  }
}

TEST(RagdollStarterTest, ACapsuleReachesFromItsBoneToTheChildStraightDownToo)
{
  const auto skeleton = skeletonOf(mannequin());
  const auto definition = starterRagdoll(skeleton);
  const auto* shin = bodyOn(definition, "left_shin");
  ASSERT_NE(shin, nullptr);
  ASSERT_EQ(shin->shape.kind, RagdollShapeKind::Capsule);

  const auto model = modelPose(skeleton);
  const auto placed = place(*shin, skeleton);
  const glm::vec3 halfway = placed.direction * (placed.height / 2.0f);
  expectNear(placed.center - halfway, model[static_cast<std::size_t>(skeleton.findBone("left_shin"))].translation,
             "shin end");
  expectNear(placed.center + halfway, model[static_cast<std::size_t>(skeleton.findBone("left_foot"))].translation,
             "foot end");
  expectNear(placed.axis, {0.0f, -1.0f, 0.0f}, "axis");
  // 20% of 0.42 is under the ceiling of 6% of the 1.46 size.
  EXPECT_NEAR(placed.radius, 0.084f, tolerance);

  // A leaf turns away from its parent.
  const auto* foot = bodyOn(definition, "left_foot");
  ASSERT_NE(foot, nullptr);
  EXPECT_EQ(foot->shape.kind, RagdollShapeKind::Sphere);
  expectNear(place(*foot, skeleton).axis, {0.0f, -1.0f, 0.0f}, "foot axis");
  EXPECT_NEAR(foot->shape.radius, 0.05f * 1.46f, tolerance);
}

TEST(RagdollStarterTest, ARootOnTheFloorGetsNoBody)
{
  auto bones = mannequin();
  for (auto& each : bones)
  {
    each.parent = static_cast<int16_t>(each.parent + 1);
  }
  bones.insert(bones.begin(), bone("root", -1, {}));
  const auto skeleton = skeletonOf(bones);
  const auto definition = starterRagdoll(skeleton);

  EXPECT_EQ(bodyOn(definition, "root"), nullptr);
  EXPECT_EQ(definition.bodies.size(), skeleton.getBones().size() - 1);
  const auto binding = bindRagdoll(definition, skeleton);
  EXPECT_EQ(definition.bodies.front().bone, "hips");
  EXPECT_EQ(binding.links.front().parentBody, -1);
}

TEST(RagdollStarterTest, FingersDropAndTheHandStays)
{
  auto bones = mannequin();
  const int hand = skeletonOf(bones).findBone("left_hand");
  for (const float x : {-0.02f, 0.02f})
  {
    const std::string name = x < 0.0f ? "index" : "thumb";
    const int first = addBone(bones, name + "0", hand, {x, -0.08f, 0.0f});
    const int second = addBone(bones, name + "1", first, {0.0f, -0.03f, 0.0f});
    addBone(bones, name + "2", second, {0.0f, -0.025f, 0.0f});
  }
  const auto definition = starterRagdoll(skeletonOf(bones));

  EXPECT_EQ(boneNames(definition), boneNames(starterRagdoll(skeletonOf(mannequin()))));
  ASSERT_NE(bodyOn(definition, "left_hand"), nullptr);
  EXPECT_EQ(bodyOn(definition, "left_hand")->shape.kind, RagdollShapeKind::Sphere);
}

TEST(RagdollStarterTest, AnUnrealStyleRigGetsNoBodyOnItsHelpers)
{
  const auto skeleton = skeletonOf(unrealRig());
  const auto definition = starterRagdoll(skeleton);

  EXPECT_EQ(problemOf(definition), "");
  const std::vector<std::string> expected{
    "pelvis", "spine_04", "spine_05", "neck", "head",
    "clavicle_l", "upperarm_l", "lowerarm_l", "hand_l",
    "clavicle_r", "upperarm_r", "lowerarm_r", "hand_r",
    "thigh_l", "calf_l", "foot_l", "ball_l",
    "thigh_r", "calf_r", "foot_r", "ball_r"
  };
  EXPECT_EQ(boneNames(definition), expected);
  EXPECT_EQ(bindRagdoll(definition, skeleton).links.front().parentBody, -1);
}

TEST(RagdollStarterTest, ShapesReachTheNextBodyThroughDroppedBones)
{
  const auto bones = unrealRig();
  const auto skeleton = skeletonOf(bones);
  const auto definition = starterRagdoll(skeleton);

  const auto* pelvis = bodyOn(definition, "pelvis");
  ASSERT_NE(pelvis, nullptr);
  ASSERT_EQ(pelvis->shape.kind, RagdollShapeKind::Box);
  const auto box = place(*pelvis, skeleton);
  EXPECT_GE(box.center.y + box.halfExtents.y, modelPosition(bones, "spine_04").y);

  const auto* upperArm = bodyOn(definition, "upperarm_l");
  ASSERT_NE(upperArm, nullptr);
  ASSERT_EQ(upperArm->shape.kind, RagdollShapeKind::Capsule);
  const auto capsule = place(*upperArm, skeleton);
  expectNear(capsule.center + capsule.direction * (capsule.height / 2.0f), modelPosition(bones, "lowerarm_l"), "elbow");
}

TEST(RagdollStarterTest, ARobotArmKeepsTheLinksBeforeItsJaws)
{
  std::vector<Bone> bones;
  const int base = addBone(bones, "base", -1, {});
  const int shoulder = addBone(bones, "shoulder", base, {0.0f, 0.2f, 0.0f});
  const int upper = addBone(bones, "upper", shoulder, {0.0f, 0.5f, 0.0f});
  const int fore = addBone(bones, "fore", upper, {0.4f, 0.0f, 0.0f});
  const int wrist = addBone(bones, "wrist", fore, {0.15f, 0.0f, 0.0f});
  addBone(bones, "leftJaw", wrist, {0.1f, 0.0f, 0.05f});
  addBone(bones, "rightJaw", wrist, {0.1f, 0.0f, -0.05f});
  const auto skeleton = skeletonOf(bones);
  const auto definition = starterRagdoll(skeleton);

  EXPECT_EQ(definition.bodies.size(), bones.size());
  ASSERT_NE(bodyOn(definition, "wrist"), nullptr);
  EXPECT_EQ(bodyOn(definition, "wrist")->shape.kind, RagdollShapeKind::Box);
}

TEST(RagdollStarterTest, AChainKeepsItsBones)
{
  const auto definition = starterRagdoll(skeletonOf(chain(6, 0.3f)));

  ASSERT_EQ(definition.bodies.size(), 6u);
  EXPECT_EQ(definition.bodies.front().shape.kind, RagdollShapeKind::Capsule);
  EXPECT_EQ(definition.bodies.back().shape.kind, RagdollShapeKind::Sphere);
  EXPECT_EQ(problemOf(definition), "");
}

TEST(RagdollStarterTest, AChainOfShortLinksKeepsThemAll)
{
  // Each link is under 4% of the chain's length.
  const auto definition = starterRagdoll(skeletonOf(chain(40, 0.1f)));

  EXPECT_EQ(definition.bodies.size(), 40u);
  EXPECT_EQ(problemOf(definition), "");
}

TEST(RagdollStarterTest, ACentimeterRigGetsTheSameShapes)
{
  const auto expectedSkeleton = skeletonOf(mannequin());
  const auto expected = starterRagdoll(expectedSkeleton);

  for (const float unit : {100.0f, 0.01f})
  {
    auto bones = mannequin();
    bones.front().rest.scale = 1.0f / unit;
    for (std::size_t i = 1; i < bones.size(); ++i)
    {
      bones[i].rest.translation *= unit;
    }
    const auto skeleton = skeletonOf(bones);
    const auto definition = starterRagdoll(skeleton);

    ASSERT_EQ(boneNames(definition), boneNames(expected));
    for (std::size_t i = 0; i < expected.bodies.size(); ++i)
    {
      expectSamePlace(definition.bodies[i], skeleton, expected.bodies[i], expectedSkeleton);
    }
  }
}

TEST(RagdollStarterTest, AReachingChildAtItsParentsOriginGetsASphere)
{
  // "hub" is long enough to keep through "stub", which drops, so its one reaching child is the helper on top of it.
  const auto skeleton = skeletonOf({
    bone("hub", -1, {}),
    bone("helper", 0, {}),
    bone("limb", 1, {0.0f, 4.0f, 0.0f}),
    bone("stub", 0, {1.0f, 0.0f, 0.0f}),
    bone("tip", 3, {0.01f, 0.0f, 0.0f})
  });
  const auto definition = starterRagdoll(skeleton);

  EXPECT_EQ(problemOf(definition), "");
  const auto* hub = bodyOn(definition, "hub");
  ASSERT_NE(hub, nullptr);
  EXPECT_EQ(hub->shape.kind, RagdollShapeKind::Sphere);
  EXPECT_NEAR(hub->shape.radius, 0.05f * 4.0f, tolerance);
  EXPECT_EQ(bodyOn(definition, "stub"), nullptr);
}

TEST(RagdollStarterTest, OneBoneOrOnePlaceGivesOneSphereWithAllTheMass)
{
  for (const auto& bones : {std::vector<Bone>{bone("only", -1, {1.0f, 2.0f, 3.0f})},
                            std::vector<Bone>{bone("only", -1, {}), bone("other", 0, {})}})
  {
    const auto definition = starterRagdoll(skeletonOf(bones), 12.0f);

    EXPECT_EQ(problemOf(definition), "");
    ASSERT_EQ(definition.bodies.size(), 1u);
    EXPECT_EQ(definition.bodies.front().bone, "only");
    EXPECT_EQ(definition.bodies.front().shape.kind, RagdollShapeKind::Sphere);
    EXPECT_FLOAT_EQ(definition.bodies.front().shape.radius, RagdollShape{}.radius);
    EXPECT_FLOAT_EQ(definition.bodies.front().mass, 12.0f);
  }
}

TEST(RagdollStarterTest, TwoRootsGetSeparateBodies)
{
  auto bones = chain(3, 0.3f);
  const int root = addBone(bones, "second", -1, {0.0f, 1.0f, 0.0f});
  addBone(bones, "secondEnd", root, {0.0f, 0.5f, 0.0f});
  const auto skeleton = skeletonOf(bones);
  const auto definition = starterRagdoll(skeleton);

  ASSERT_EQ(definition.bodies.size(), 5u);
  const auto binding = bindRagdoll(definition, skeleton);
  EXPECT_EQ(binding.links[0].parentBody, -1);
  EXPECT_EQ(binding.links[3].parentBody, -1);
  EXPECT_EQ(binding.links[4].parentBody, 3);
}

TEST(RagdollStarterTest, AMassThatCannotBeSharedIsReplacedByTheDefault)
{
  const auto skeleton = skeletonOf(mannequin());

  constexpr float infinity = std::numeric_limits<float>::infinity();
  constexpr float notANumber = std::numeric_limits<float>::quiet_NaN();

  for (const float mass : {0.0f, -5.0f, infinity, notANumber})
  {
    EXPECT_NEAR(massOf(starterRagdoll(skeleton, mass)), 70.0f, 1e-3f) << mass;
  }
  EXPECT_NEAR(massOf(starterRagdoll(skeleton, 7.0f)), 7.0f, 1e-3f);

  for (const auto& body : starterRagdoll(skeleton, 1e-6f).bodies)
  {
    EXPECT_FLOAT_EQ(body.mass, RigidBody::minMass) << body.bone;
  }
}

TEST(RagdollStarterTest, EverySkeletonGivesAUsableDefinition)
{
  std::mt19937 random(20270101);
  for (int i = 0; i < 500; ++i)
  {
    const auto skeleton = skeletonOf(randomBones(random));
    const auto definition = starterRagdoll(skeleton);
    ASSERT_EQ(problemOf(definition), "") << "skeleton " << i;

    const float lightest = 0.5f * 70.0f / static_cast<float>(definition.bodies.size());
    for (const auto& body : definition.bodies)
    {
      ASSERT_GE(body.mass, lightest * 0.9999f) << "skeleton " << i;
    }
  }
}
