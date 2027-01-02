#include <gtest/gtest.h>

#include "EditBroadcast.h"
#include "EditBroadcastFixtures.h"
#include "TestScene.h"
#include "assets/AssetRegistry.h"
#include "objects/Object.h"
#include "objects/ObjectManager.h"
#include "objects/components/HingeJoint.h"
#include "objects/components/RigidBody.h"
#include "objects/components/Script.h"

#include <Protocol.h>
#include <memory>
#include <nlohmann/json.hpp>
#include <string>
#include <uuid.h>
#include <vector>

namespace {
  using namespace editBroadcastFixtures;
  using replication::Broadcast;

  uuids::uuid uuidNamed(const std::string& text)
  {
    return uuids::uuid::from_string(text).value();
  }

  const uuids::uuid copyUUID = uuidNamed("123e4567-e89b-12d3-a456-426614174001");
  const uuids::uuid secondUUID = uuidNamed("123e4567-e89b-12d3-a456-426614174002");

  nlohmann::json prefabBody()
  {
    const fixtures::Scene scratch;
    const auto root = addObject(scratch, "Crate", { 1.0f, 0.0f, 0.0f });
    addChildObject(scratch, "Lid", root);

    return root->serialize();
  }
}

TEST(EditBroadcastCreatedTest, ADuplicatedSubtreeKeepsTheServersUuidsAndItsOwnJoints)
{
  Session session;
  const auto joint = std::make_shared<HingeJoint>();
  session.grandchild->addComponent(joint);
  joint->setConnectedObject(session.child->getUUID());
  session.viewA = joinView(session.server);
  session.viewB = joinView(session.server);

  session.replayed(replication::buildDuplicateObject(session.parent->getUUID(), &copyUUID));

  const auto copy = session.viewA->getObjectByUUID(copyUUID);
  ASSERT_TRUE(copy);
  const auto copiedChild = copy->getChildren().at(0);
  const auto copiedJoint = copiedChild->getChildren().at(0)->getComponent<HingeJoint>(ComponentType::hingeJoint);
  ASSERT_TRUE(copiedJoint);
  EXPECT_NE(copiedChild->getUUID(), session.child->getUUID());
  EXPECT_EQ(copiedJoint->getConnectedObject(), copiedChild->getUUID());

  // An op that names no uuid is given one.
  session.replayed(replication::buildDuplicateObject(session.other->getUUID()));
}

TEST(EditBroadcastCreatedTest, ViewsGetDuplicatesThatNameEachOther)
{
  for (const bool running : { false, true })
  {
    SCOPED_TRACE(running);
    Session session;
    const auto joint = std::make_shared<HingeJoint>();
    session.other->addComponent(joint);
    joint->setConnectedObject(session.child->getUUID());
    session.viewA = joinView(session.server);
    session.viewB = joinView(session.server);
    if (running)
    {
      session.server.objectManager->start();
    }

    session.replayed(replication::buildBatch({
      replication::buildDuplicateObject(session.other->getUUID(), &copyUUID),
      replication::buildDuplicateObject(session.parent->getUUID(), &secondUUID) }));

    const auto childCopy = session.viewA->getObjectByUUID(secondUUID)->getChildren().at(0);
    const auto viewJoint = session.viewA->getObjectByUUID(copyUUID)
                             ->getComponent<HingeJoint>(ComponentType::hingeJoint);
    ASSERT_TRUE(viewJoint);
    EXPECT_EQ(viewJoint->getConnectedObject(), childCopy->getUUID());
  }
}

TEST(EditBroadcastCreatedTest, AnInstantiatedPrefabReachesViewsAndCanBeRemoved)
{
  Session session;
  const auto prefab = secondUUID;
  session.assets.registerAsset(
    { .uuid = prefab, .type = AssetType::Prefab, .path = "Crate", .body = prefabBody().dump() });
  const auto parent = session.child->getUUID();

  session.replayed(replication::buildInstantiatePrefab(prefab, &parent, &copyUUID));
  session.replayed(replication::buildInstantiatePrefab(prefab));
  session.replayed(replication::buildRemoveSubtree(copyUUID));
}

TEST(EditBroadcastCreatedTest, ADeleteIsUndoneByRestoringTheBody)
{
  const Session session;
  const nlohmann::json body = session.child->serialize();
  const auto parent = session.parent->getUUID();

  session.replayed(replication::buildRemoveSubtree(session.child->getUUID()));
  session.replayed(replication::buildRestoreObject(body, &parent, 0));
}

TEST(EditBroadcastCreatedTest, MultiDuplicateAndMultiRestoreKeepTheServersSiblingOrder)
{
  Session session;
  session.assets.registerAsset(
    { .uuid = copyUUID, .type = AssetType::Prefab, .path = "Crate", .body = prefabBody().dump() });
  const auto third = addObject(session.server, "Third");
  const nlohmann::json otherBody = session.other->serialize();
  const nlohmann::json thirdBody = third->serialize();
  session.viewA = joinView(session.server);
  session.viewB = joinView(session.server);

  // The prefab lands inside the first copy, so it travels in that copy's body.
  session.replayed(replication::buildBatch({
    replication::buildDuplicateObject(third->getUUID(), &secondUUID),
    replication::buildInstantiatePrefab(copyUUID, &secondUUID),
    replication::buildDuplicateObject(session.child->getUUID()),
    replication::buildDuplicateObject(session.parent->getUUID()),
    replication::buildDuplicateObject(session.other->getUUID()) }));
  ASSERT_EQ(session.viewA->getObjectByUUID(secondUUID)->getChildren().size(), 1u);

  session.replayed(replication::buildBatch({ replication::buildRemoveSubtree(session.other->getUUID()),
                                             replication::buildRemoveSubtree(third->getUUID()) }));
  session.replayed(replication::buildBatch({ replication::buildRestoreObject(thirdBody, nullptr, 1),
                                             replication::buildRestoreObject(otherBody, nullptr, 1) }));
}

TEST(EditBroadcastCreatedTest, ADuplicateInARunningSceneShowsTheLiveValues)
{
  const Session session;
  const auto body = fixtures::addRigidBody(session.other);
  const auto view = joinView(session.server);
  session.server.objectManager->start();
  const glm::vec3 live{ 3.0f, 0.0f, 0.0f };
  body->setVelocity(live);

  const auto sent = serverHandles(session.server,
                                  replication::buildDuplicateObject(session.other->getUUID(), &copyUUID));
  ASSERT_EQ(sent.size(), 2u);
  EXPECT_EQ(sent.back().getType(), net::MessageType::objectComponentsChanged);

  const auto velocity = [&view] {
    const auto copy = view->getObjectByUUID(copyUUID);
    return copy->getComponent<RigidBody>(ComponentType::rigidBody)->getVelocity();
  };

  receive(*view, sent.front());
  EXPECT_EQ(velocity(), glm::vec3(0.0f));
  receive(*view, sent.back());
  EXPECT_EQ(velocity(), live);
}

TEST(EditBroadcastCreatedTest, ARestoredSubtreeSendsEveryScriptsFields)
{
  const Session session;
  for (const auto& object : { session.child, session.grandchild })
  {
    const auto id = object->getUUID();
    ASSERT_EQ(replication::applySceneEdit(*session.server.objectManager, replication::buildAddScript(id, "Spin")),
              replication::SceneEditResult::applied);
  }

  const nlohmann::json body = session.child->serialize();
  const auto parent = session.parent->getUUID();
  session.server.objectManager->removeSubtree(session.child);
  const auto restore = replication::buildRestoreObject(body, &parent, 0);
  ASSERT_EQ(replication::applySceneEdit(*session.server.objectManager, restore),
            replication::SceneEditResult::applied);

  EXPECT_EQ(replication::buildAddedScriptEdits(*session.server.objectManager, restore).size(), 2u);

  auto malformed = restore;
  malformed.at("body").at("scripts").push_back(5);
  EXPECT_EQ(replication::addedScripts(malformed).size(), 2u);
}

TEST(EditBroadcastCreatedTest, MixedBatchesAndUnsendableResultsKeepTheSnapshot)
{
  const Session session;
  const auto duplicate = replication::buildDuplicateObject(session.other->getUUID(), &copyUUID);
  const auto rename = replication::buildRenameObject(session.other->getUUID(), "Name");

  EXPECT_EQ(replication::planSceneEdit(duplicate).broadcast, Broadcast::createdObjects);
  EXPECT_EQ(replication::planSceneEdit(replication::buildBatch({ duplicate, duplicate })).broadcast,
            Broadcast::createdObjects);
  EXPECT_EQ(replication::planSceneEdit(replication::buildBatch({ duplicate, rename })).broadcast,
            Broadcast::snapshot);

  ASSERT_EQ(replication::applySceneEdit(*session.server.objectManager, duplicate),
            replication::SceneEditResult::applied);
  const auto sent = replication::buildCreatedObjectMessages(*session.server.objectManager, duplicate);
  ASSERT_TRUE(sent.has_value());
  const auto bytes = sent->front().size();
  EXPECT_TRUE(replication::buildCreatedObjectMessages(*session.server.objectManager, duplicate, bytes));
  EXPECT_FALSE(replication::buildCreatedObjectMessages(*session.server.objectManager, duplicate, bytes - 1));

  // Not valid UTF-8, as a script may name an object.
  session.server.objectManager->getObjectByUUID(copyUUID)->setName("\xff");
  EXPECT_FALSE(replication::buildCreatedObjectMessages(*session.server.objectManager, duplicate));
}

TEST(EditBroadcastCreatedTest, DuplicatingOneObjectOfFiveThousandSendsAFewKilobytes)
{
  const fixtures::Scene server;
  std::shared_ptr<Object> last;
  for (int i = 0; i < 5000; ++i)
  {
    last = addObject(server, "Object " + std::to_string(i));
  }

  const auto view = joinView(server);
  const auto sent = serverHandles(server, replication::buildDuplicateObject(last->getUUID(), &copyUUID));
  ASSERT_EQ(sent.size(), 1u);
  EXPECT_LT(sent.front().size(), 4096u);

  receive(*view, sent.front());
  EXPECT_TRUE(view->getObjectByUUID(copyUUID));
}
