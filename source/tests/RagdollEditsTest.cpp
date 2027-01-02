#include <gtest/gtest.h>

#include "RecordEditsFixtures.h"
#include "Replication.h"
#include "edits/EditHistory.h"
#include "edits/RecordEdits.h"
#include "scenes/SceneManager.h"

#include <RagdollEdits.h>
#include <glm/geometric.hpp>
#include <glm/vec3.hpp>
#include <glm/gtc/quaternion.hpp>
#include <nlohmann/json.hpp>
#include <uuid.h>

#include <algorithm>
#include <string>
#include <vector>

namespace {
  using json = nlohmann::json;

  uuids::uuid knight()
  {
    return uuids::uuid::from_string("6f9619ff-8b86-4d01-b42d-00cf4fc964ff").value();
  }

  Bone boneAt(const std::string& name, const int16_t parent, const glm::vec3& translation)
  {
    return { .name = name, .parent = parent, .rest = { .translation = translation } };
  }

  // A chain of three long bones, so the starter gives each a body.
  Skeleton chain()
  {
    return Skeleton::create({ boneAt("hip", -1, { 0.0f, 0.0f, 0.0f }), boneAt("spine", 0, { 0.0f, 1.0f, 0.0f }),
                              boneAt("head", 1, { 0.0f, 1.0f, 0.0f }) }).value();
  }

  RagdollBody bodyOn(const std::string& bone, const float mass = 2.0f)
  {
    return { .bone = bone, .mass = mass };
  }

  std::string bodyOf(const std::vector<RagdollBody>& bodies)
  {
    return makeRagdollRecord(knight(), { bodies }).body;
  }

  const auto first = makeRagdollRecord(knight(), {}).uuid;
  const auto second = uuids::uuid::from_string("22222222-2222-4222-8222-222222222222").value();

  class RagdollEditsTest : public testing::Test
  {
  protected:
    struct Commit {
      uuids::uuid uuid;
      std::string name;
      std::string body;
    };

    RagdollEdits m_edits;
    std::vector<Commit> m_commits;
    const Skeleton m_skeleton = chain();
    const std::string m_start = bodyOf({ bodyOn("hip", 4.0f), bodyOn("spine") });

    void SetUp() override
    {
      m_edits.setCommitCallback([this](const uuids::uuid& uuid, const std::string& name, const std::string& body) {
        m_commits.push_back({ uuid, name, body });
      });
      m_edits.select(first, "Knight", m_start);
    }

    [[nodiscard]] RagdollBody body(const std::string& bone) const
    {
      const auto& bodies = m_edits.definition()->bodies;

      return *std::ranges::find(bodies, bone, &RagdollBody::bone);
    }
  };
}

TEST_F(RagdollEditsTest, ADragCommitsOnceAndKeepsTheSkeletonKey)
{
  RagdollBody hip = body("hip");
  hip.mass = 5.0f;
  EXPECT_TRUE(m_edits.editBody(hip));
  m_edits.endFrame(true);
  m_edits.select(first, "Knight", m_start);
  hip.mass = 6.0f;
  EXPECT_TRUE(m_edits.editBody(hip));
  EXPECT_TRUE(m_commits.empty());

  m_edits.endFrame(false);
  m_edits.endFrame(false);

  ASSERT_EQ(m_commits.size(), 1u);
  EXPECT_EQ(m_commits[0].uuid, first);
  EXPECT_EQ(m_commits[0].name, "Knight");
  EXPECT_EQ(json::parse(m_commits[0].body), json::parse(bodyOf({ bodyOn("hip", 6.0f), bodyOn("spine") })));
}

TEST_F(RagdollEditsTest, ShowingAnotherRagdollCommitsThePendingChangeFirst)
{
  EXPECT_TRUE(m_edits.removeBody("spine"));
  m_edits.select(second, "Squire", bodyOf({ bodyOn("head") }));

  ASSERT_EQ(m_commits.size(), 1u);
  EXPECT_EQ(m_commits[0].uuid, first);
  ASSERT_NE(m_edits.definition(), nullptr);
  EXPECT_EQ(m_edits.definition()->bodies.front().bone, "head");
}

TEST_F(RagdollEditsTest, AnUnchangedResultCommitsNothing)
{
  RagdollBody hip = body("hip");
  EXPECT_FALSE(m_edits.editBody(hip));
  hip.mass = 5.0f;
  EXPECT_TRUE(m_edits.editBody(hip));
  hip.mass = 4.0f;
  EXPECT_TRUE(m_edits.editBody(hip));

  m_edits.settle();

  EXPECT_TRUE(m_commits.empty());
}

TEST_F(RagdollEditsTest, ABodyChangedUnderneathReplacesTheCopyAndABrokenOneShowsNone)
{
  m_edits.select(first, "Knight", bodyOf({ bodyOn("hip", 9.0f) }));
  ASSERT_NE(m_edits.definition(), nullptr);
  EXPECT_EQ(m_edits.definition()->bodies.size(), 1u);
  EXPECT_EQ(body("hip").mass, 9.0f);

  m_edits.select(first, "Knight", "not json");
  EXPECT_EQ(m_edits.definition(), nullptr);
  EXPECT_EQ(m_edits.selectedBody(), nullptr);
  EXPECT_FALSE(m_edits.addBody(m_skeleton, "head"));
  EXPECT_FALSE(m_edits.reset(m_skeleton));
  m_edits.settle();
  EXPECT_TRUE(m_commits.empty());
}

TEST_F(RagdollEditsTest, AnAddedBodyTakesTheStartersShapeAndTheMeanMass)
{
  const auto starter = starterRagdoll(m_skeleton);
  const auto head = std::ranges::find(starter.bodies, "head", &RagdollBody::bone);
  ASSERT_NE(head, starter.bodies.end());

  EXPECT_TRUE(m_edits.addBody(m_skeleton, "head"));

  EXPECT_EQ(body("head").shape, head->shape);
  EXPECT_EQ(body("head").joint, head->joint);
  EXPECT_EQ(body("head").mass, 3.0f);
  ASSERT_NE(m_edits.selectedBody(), nullptr);
  EXPECT_EQ(m_edits.selectedBody()->bone, "head");
  EXPECT_FALSE(m_edits.addBody(m_skeleton, "head"));
  EXPECT_FALSE(m_edits.addBody(m_skeleton, "tail"));
}

TEST_F(RagdollEditsTest, ABoneTheStarterSkipsGetsADefaultBody)
{
  const auto skeleton = Skeleton::create({ boneAt("hip", -1, { 0.0f, 0.0f, 0.0f }),
                                           boneAt("spine", 0, { 0.0f, 1.0f, 0.0f }),
                                           boneAt("finger", 1, { 0.0f, 0.001f, 0.0f }) }).value();
  const auto starter = starterRagdoll(skeleton);
  ASSERT_EQ(std::ranges::find(starter.bodies, "finger", &RagdollBody::bone), starter.bodies.end());

  EXPECT_TRUE(m_edits.addBody(skeleton, "finger"));

  EXPECT_EQ(body("finger").shape, RagdollShape{});
  EXPECT_EQ(body("finger").joint, RagdollJoint{});
}

TEST_F(RagdollEditsTest, TheLastBodyStaysAndResetBringsTheStarterBack)
{
  EXPECT_TRUE(m_edits.removeBody("hip"));
  EXPECT_FALSE(m_edits.removeBody("spine"));
  EXPECT_FALSE(m_edits.removeBody("tail"));
  ASSERT_EQ(m_edits.definition()->bodies.size(), 1u);

  EXPECT_TRUE(m_edits.reset(m_skeleton));
  EXPECT_EQ(*m_edits.definition(), starterRagdoll(m_skeleton));
  EXPECT_FALSE(m_edits.reset(m_skeleton));
}

TEST_F(RagdollEditsTest, EditsAreClampedIntoWhatARagdollAccepts)
{
  RagdollBody hip = body("hip");
  hip.mass = -1.0f;
  hip.shape.radius = -2.0f;
  hip.shape.height = 0.0f;
  hip.shape.halfExtents = { -1.0f, 0.5f, 0.0f };
  hip.joint.swingLimit = 400.0f;
  hip.joint.damping = -3.0f;
  hip.joint.axis = { 0.0f, 3.0f, 4.0f };

  EXPECT_TRUE(m_edits.editBody(hip));

  const auto edited = body("hip");
  EXPECT_EQ(edited.mass, RigidBody::minMass);
  EXPECT_EQ(edited.shape.radius, minRagdollSize);
  EXPECT_EQ(edited.shape.height, minRagdollSize);
  EXPECT_EQ(edited.shape.halfExtents, glm::vec3(minRagdollSize, 0.5f, minRagdollSize));
  EXPECT_EQ(edited.joint.swingLimit, 180.0f);
  EXPECT_EQ(edited.joint.damping, 0.0f);
  EXPECT_NEAR(edited.joint.axis.y, 0.6f, 1e-6f);
  EXPECT_NEAR(edited.joint.axis.z, 0.8f, 1e-6f);
  EXPECT_FALSE(ragdollProblem(*m_edits.definition()).has_value());
}

TEST_F(RagdollEditsTest, AZeroAxisKeepsTheOldOne)
{
  RagdollBody hip = body("hip");
  const auto axis = hip.joint.axis;
  hip.joint.axis = glm::vec3(0.0f);
  EXPECT_FALSE(m_edits.editBody(hip));

  hip.mass = 7.0f;
  EXPECT_TRUE(m_edits.editBody(hip));
  EXPECT_EQ(body("hip").joint.axis, axis);
}

TEST_F(RagdollEditsTest, MovingOneLimitPastTheOtherDragsItAlong)
{
  RagdollBody hip = body("hip");
  hip.joint.lowerLimit = 60.0f;
  EXPECT_TRUE(m_edits.editBody(hip));
  EXPECT_EQ(body("hip").joint.lowerLimit, 60.0f);
  EXPECT_EQ(body("hip").joint.upperLimit, 60.0f);

  hip = body("hip");
  hip.joint.upperLimit = -200.0f;
  EXPECT_TRUE(m_edits.editBody(hip));
  EXPECT_EQ(body("hip").joint.lowerLimit, -180.0f);
  EXPECT_EQ(body("hip").joint.upperLimit, -180.0f);
}

TEST_F(RagdollEditsTest, TypingALimitLeavesTheOtherWhereTheGestureFoundIt)
{
  RagdollBody hip = body("hip");
  hip.joint.lowerLimit = 20.0f;
  EXPECT_TRUE(m_edits.editBody(hip));
  m_edits.settle();

  for (const float typed : { 9.0f, 90.0f })
  {
    hip = *m_edits.shownBody();
    hip.joint.upperLimit = typed;
    EXPECT_TRUE(m_edits.editBody(hip));
    EXPECT_FALSE(ragdollProblem(*m_edits.definition()).has_value());
  }

  EXPECT_EQ(body("hip").joint.lowerLimit, 20.0f);
  EXPECT_EQ(body("hip").joint.upperLimit, 90.0f);
}

TEST_F(RagdollEditsTest, TypingALowerLimitLeavesTheUpperWhereTheGestureFoundIt)
{
  for (const float typed : { 90.0f, 9.0f })
  {
    RagdollBody hip = *m_edits.shownBody();
    hip.joint.lowerLimit = typed;
    EXPECT_TRUE(m_edits.editBody(hip));
  }

  EXPECT_EQ(body("hip").joint.lowerLimit, 9.0f);
  EXPECT_EQ(body("hip").joint.upperLimit, 45.0f);
}

TEST_F(RagdollEditsTest, ALimitEnteredEarlierInTheGestureIsKept)
{
  RagdollBody hip = body("hip");
  hip.joint.lowerLimit = 10.0f;
  EXPECT_TRUE(m_edits.editBody(hip));
  hip = *m_edits.shownBody();
  hip.joint.upperLimit = 30.0f;
  EXPECT_TRUE(m_edits.editBody(hip));

  EXPECT_EQ(body("hip").joint.lowerLimit, 10.0f);
  EXPECT_EQ(body("hip").joint.upperLimit, 30.0f);
}

TEST_F(RagdollEditsTest, AnAxisStaysAsEnteredUntilTheGestureEnds)
{
  for (const float typed : { 1.0f, 10.0f })
  {
    RagdollBody hip = *m_edits.shownBody();
    hip.joint.axis.y = typed;
    EXPECT_TRUE(m_edits.editBody(hip));
    EXPECT_EQ(m_edits.shownBody()->joint.axis, glm::vec3(1.0f, typed, 0.0f));
    EXPECT_FALSE(ragdollProblem(*m_edits.definition()).has_value());
  }

  m_edits.settle();

  const auto expected = glm::normalize(glm::vec3(1.0f, 10.0f, 0.0f));
  EXPECT_NEAR(body("hip").joint.axis.x, expected.x, 1e-6f);
  EXPECT_NEAR(body("hip").joint.axis.y, expected.y, 1e-6f);
  EXPECT_EQ(m_edits.shownBody()->joint.axis, body("hip").joint.axis);
  ASSERT_EQ(m_commits.size(), 1u);
}

TEST_F(RagdollEditsTest, AZeroAxisFallsBackToTheGesturesStart)
{
  RagdollBody hip = *m_edits.shownBody();
  const auto start = hip.joint.axis;
  hip.joint.axis = { 1.0f, 1.0f, 0.0f };
  EXPECT_TRUE(m_edits.editBody(hip));
  hip.joint.axis = glm::vec3(0.0f);
  EXPECT_TRUE(m_edits.editBody(hip));
  EXPECT_EQ(m_edits.shownBody()->joint.axis, glm::vec3(0.0f));

  m_edits.settle();

  EXPECT_EQ(m_edits.shownBody()->joint.axis, start);
  EXPECT_TRUE(m_commits.empty());
}

TEST_F(RagdollEditsTest, APendingChangeSurvivesADifferentBodyFromUnderneath)
{
  RagdollBody hip = body("hip");
  hip.mass = 7.0f;
  EXPECT_TRUE(m_edits.editBody(hip));

  m_edits.select(first, "Knight", bodyOf({ bodyOn("hip", 9.0f) }));

  EXPECT_EQ(body("hip").mass, 7.0f);
  m_edits.settle();
  ASSERT_EQ(m_commits.size(), 1u);
  EXPECT_EQ(json::parse(m_commits[0].body), json::parse(bodyOf({ bodyOn("hip", 7.0f), bodyOn("spine") })));
}

TEST(RagdollEdits, RowsFollowTheSkeletonAndNameTheBodyAbove)
{
  const RagdollDefinition definition{ { bodyOn("tail"), bodyOn("head"), bodyOn("hip") } };

  const auto rows = ragdollRows(definition, chain());

  ASSERT_EQ(rows.size(), 3u);
  EXPECT_EQ(rows[0].body, 2u);
  EXPECT_EQ(rows[0].above, "");
  EXPECT_EQ(rows[1].body, 1u);
  EXPECT_EQ(rows[1].above, "hip");
  EXPECT_EQ(rows[2].body, 0u);
  EXPECT_EQ(rows[2].bone, -1);
  EXPECT_EQ(bonesWithoutBody(definition, chain()), std::vector<std::string>{ "spine" });
}

TEST(RagdollEdits, ShownDegreesStayUntilTheRotationChangesFromOutside)
{
  RagdollRotationField field;
  // The same rotation as a smaller triple, which a round trip would give back instead.
  const glm::vec3 typed(0.0f, 135.0f, 0.0f);
  const auto rotation = field.turnedTo(typed);
  EXPECT_EQ(field.degrees(rotation), typed);

  const auto other = glm::quat(1.0f, 0.0f, 0.0f, 0.0f);
  EXPECT_EQ(field.degrees(other), glm::vec3(0.0f));
  EXPECT_NE(field.degrees(rotation), typed);
}

TEST(RagdollEdits, UndoRestoresTheBodyAnUpdateReplaced)
{
  recordEditsFixtures::AssetScene scene;
  SceneManager scenes;
  edits::EditHistory history;
  scene.assetRegistry.registerAsset(makeSkeletonRecord(knight(), chain()));
  const auto added = newRagdollAsset(knight(), chain());
  ASSERT_TRUE(replication::applyAddAsset(scene.assetRegistry, scenes, scene.componentRegistry, added));
  ASSERT_NE(scene.assetRegistry.ragdoll(first), nullptr);
  EXPECT_EQ(scene.assetRegistry.ragdoll(first)->ragdoll, starterRagdoll(chain()));

  RagdollEdits edits;
  std::string committed;
  edits.setCommitCallback([&committed](const uuids::uuid&, const std::string&, const std::string& body) {
    committed = body;
  });
  edits.select(first, added.at("name"), added.at("body"));
  ASSERT_TRUE(edits.removeBody("head"));
  edits.settle();

  auto update = added;
  update["body"] = committed;
  const auto command = edits::commandForAddAsset(update, scene.assetRegistry);
  ASSERT_TRUE(command.has_value());
  ASSERT_TRUE(replication::applyAddAsset(scene.assetRegistry, scenes, scene.componentRegistry, update));
  history.record(*command);
  EXPECT_EQ(scene.assetRegistry.ragdoll(first)->ragdoll.bodies.size(), 2u);

  const auto outcome = history.undo(*scene.objectManager, &scene.assetRegistry);
  ASSERT_EQ(outcome.result, edits::HistoryResult::applied);
  ASSERT_TRUE(outcome.messagePayload.has_value());
  ASSERT_TRUE(replication::applyAddAsset(scene.assetRegistry, scenes, scene.componentRegistry,
                                         replication::unpackAddAsset(*outcome.messagePayload)));
  EXPECT_EQ(scene.assetRegistry.ragdoll(first)->ragdoll, starterRagdoll(chain()));
}
