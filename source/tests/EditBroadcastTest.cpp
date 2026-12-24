#include <gtest/gtest.h>

#include "EditBroadcast.h"
#include "EditBroadcastFixtures.h"
#include "Log.h"
#include "RingBufferSink.h"
#include "TestScene.h"
#include "objects/Object.h"
#include "objects/ObjectManager.h"
#include "objects/components/RigidBody.h"
#include "objects/components/Script.h"
#include "objects/components/collisions/BoxCollider.h"
#include "objects/components/Transform.h"

#include <Protocol.h>
#include <algorithm>
#include <array>
#include <cstddef>
#include <deque>
#include <map>
#include <memory>
#include <nlohmann/json.hpp>
#include <random>
#include <string>
#include <uuid.h>
#include <vector>

namespace {
  using namespace editBroadcastFixtures;

  uuids::uuid fixedUUID()
  {
    return uuids::uuid::from_string("123e4567-e89b-12d3-a456-426614174000").value();
  }

  nlohmann::json removeByType(const uuids::uuid& object, const std::string& type)
  {
    return { { "op", "removeComponent" }, { "object", uuids::to_string(object) }, { "type", type } };
  }
}

TEST(EditBroadcastTest, ViewsMatchTheServerAfterEachReplayableOp)
{
  const Session session;
  const auto parent = session.parent->getUUID();
  const auto child = session.child->getUUID();
  const auto other = session.other->getUUID();
  const auto created = fixedUUID();

  session.replayed(replication::buildRenameObject(other, "Renamed"));
  session.replayed(replication::buildAddObject("Added", &parent, &created));
  session.replayed(replication::buildAddComponent(created, "RigidBody"));
  session.replayed(replication::buildAddScript(created, "Spin"));
  session.replayed(removeByType(created, "RigidBody"));
  auto removeScript = removeByType(created, "Script");
  removeScript["className"] = "Spin";
  session.replayed(removeScript);
  const fixtures::Scene scratch;
  const nlohmann::json box = fixtures::addBoxCollider(addObject(scratch, "Scratch"))->serialize();
  session.replayed(replication::buildAddComponent(other, "Box", &box));
  session.replayed(replication::buildReorderObject(other, nullptr, 0));
  session.replayed(replication::buildReparentObject(other, &child));
  session.replayed(replication::buildReorderObject(other, &parent, 0));
  session.replayed(replication::buildRemoveSubtree(created));
}

TEST(EditBroadcastTest, ReparentingAndRemovingUnderARotatedScaledParentAgrees)
{
  const Session session;
  const auto child = session.child->getUUID();
  const auto other = session.other->getUUID();

  session.replayed(replication::buildReparentObject(session.grandchild->getUUID(), &other));
  session.replayed(replication::buildReparentObject(other, &child));
  session.replayed(replication::buildRemoveObject(child));
  session.replayed(replication::buildRemoveObject(session.parent->getUUID()));
}

TEST(EditBroadcastTest, ABatchReplaysAsOneEdit)
{
  const Session session;
  const auto created = fixedUUID();

  session.replayed(replication::buildBatch({ replication::buildAddObject("Batched", nullptr, &created),
                                             replication::buildAddComponent(created, "RigidBody"),
                                             replication::buildRemoveSubtree(session.other->getUUID()) }));
}

TEST(EditBroadcastTest, AnAddObjectWithoutAUuidGetsTheServersUuidOnEveryView)
{
  const Session session;
  const auto edit = replication::buildAddObject("Unnamed");
  ASSERT_FALSE(edit.contains("uuid"));

  session.replayed(edit);
  session.replayed(replication::buildBatch({ edit, edit }));

  const auto replay = replication::replayableEdit(replication::buildBatch({ edit, edit }));
  ASSERT_TRUE(replay);
  EXPECT_NE(replay->at("ops")[0].at("uuid"), replay->at("ops")[1].at("uuid"));

  const auto kept = fixedUUID();
  EXPECT_EQ(replication::replayableEdit(replication::buildAddObject("Kept", nullptr, &kept))->at("uuid"),
            uuids::to_string(kept));
}

TEST(EditBroadcastTest, OtherOpsAreNotReplayedAloneOrInABatch)
{
  const auto object = fixedUUID();
  const auto rename = replication::buildRenameObject(object, "Name");
  EXPECT_TRUE(replication::replayableEdit(rename));
  EXPECT_TRUE(replication::replayableEdit(replication::buildBatch({ rename })));

  const std::vector<nlohmann::json> outOfScope = {
    replication::buildDuplicateObject(object),
    replication::buildInstantiatePrefab(object),
    { { "op", "addSceneScript" }, { "className", "Spin" } },
    { { "op", "unknown" } },
    { { "op", 5 } },
    nlohmann::json::array()
  };

  for (const auto& edit : outOfScope)
  {
    EXPECT_FALSE(replication::replayableEdit(edit)) << edit.dump();
    EXPECT_FALSE(replication::replayableEdit(replication::buildBatch({ rename, edit }))) << edit.dump();
  }

  EXPECT_FALSE(replication::replayableEdit(replication::buildBatch({ replication::buildBatch({ rename }) })));
}

TEST(EditBroadcastTest, AnAddedScriptsServerFieldsFollowTheEdit)
{
  const Session session;
  const auto other = session.other->getUUID();
  const auto add = replication::buildBatch({ replication::buildAddScript(other, "Spin") });

  ASSERT_EQ(replication::applySceneEdit(*session.server.objectManager, add), SceneEditResult::applied);

  // Stands in for ScriptSystem reading the new instance's fields into the data.
  const auto script = std::dynamic_pointer_cast<Script>(session.other->getScripts().front());
  script->setFields({ { { "name", "speed" }, { "value", 4 } } });

  ASSERT_EQ(replication::addedScripts(add).size(), 1u);
  const auto fields = replication::buildAddedScriptEdits(*session.server.objectManager, add);
  ASSERT_EQ(fields.size(), 1u);

  receive(*session.viewA, replication::buildSceneEditMessage(add));
  EXPECT_FALSE(sameScene(canonical(*session.server.objectManager), canonical(*session.viewA)));
  receive(*session.viewA, fields.front());
  EXPECT_TRUE(sameScene(canonical(*session.server.objectManager), canonical(*session.viewA)));

  // A script the same batch takes away again has no fields to send.
  auto remove = removeByType(other, "Script");
  remove["className"] = "Spin";
  const auto both = replication::buildBatch({ replication::buildAddScript(other, "Spin"), remove });
  EXPECT_EQ(replication::addedScripts(both).size(), 1u);
  ASSERT_EQ(replication::applySceneEdit(*session.server.objectManager, remove), SceneEditResult::applied);
  EXPECT_TRUE(replication::buildAddedScriptEdits(*session.server.objectManager, both).empty());
}

TEST(EditBroadcastTest, AViewMissingTheObjectLogsAnErrorAndStaysUnchanged)
{
  const Session session;
  const auto rename = replication::buildSceneEditMessage(
    replication::buildRenameObject(session.other->getUUID(), "Renamed"));

  const auto other = session.viewB->getObjectByUUID(session.other->getUUID());
  session.viewB->removeSubtree(other);
  const auto before = canonical(*session.viewB);

  const auto sink = std::make_shared<RingBufferSink>();
  Log::addSink(sink);
  const auto result = replication::applyReplayedEdit(*session.viewB, rename, nullptr, LogCategory::client);
  Log::removeSink(sink);

  EXPECT_EQ(result, SceneEditResult::unknownObject);
  EXPECT_EQ(canonical(*session.viewB), before);
  const auto entries = sink->snapshot();
  ASSERT_EQ(entries.size(), 1u);
  EXPECT_EQ(entries.front().level, LogLevel::error);

  receive(*session.viewA, rename);
  EXPECT_EQ(session.viewA->getObjectByUUID(session.other->getUUID())->getName(), "Renamed");
}

TEST(EditBroadcastTest, RenamingOneObjectOfFiveThousandSendsUnderAKilobyte)
{
  const fixtures::Scene server;
  std::shared_ptr<Object> last;
  for (int i = 0; i < 5000; ++i)
  {
    last = addObject(server, "Object " + std::to_string(i));
  }

  const auto view = joinView(server);
  const auto sent = serverHandles(server, replication::buildRenameObject(last->getUUID(), "Renamed"));
  ASSERT_EQ(sent.size(), 1u);
  EXPECT_LT(sent.front().size(), 1024u);

  net::Message snapshot(net::MessageType::snapshot);
  server.objectManager->pack(snapshot);
  EXPECT_GT(snapshot.size(), 100u * 1024u);

  receive(*view, sent.front());
  EXPECT_EQ(view->getObjectByUUID(last->getUUID())->getName(), "Renamed");
}

namespace {
  nlohmann::json randomTreeEdit(const uuids::uuid& uuid, const uuids::uuid& other, std::mt19937& rng)
  {
    const auto* parent = rng() % 2 ? &other : nullptr;

    switch (rng() % 5)
    {
      case 0: return replication::buildAddObject("Added", parent);
      case 1: return replication::buildRemoveObject(uuid);
      case 2: return replication::buildRemoveSubtree(uuid);
      case 3: return replication::buildReparentObject(uuid, parent);
      default: return replication::buildReorderObject(uuid, parent, rng() % 3);
    }
  }

  nlohmann::json randomObjectEdit(const uuids::uuid& uuid, const uuids::uuid& other, std::mt19937& rng)
  {
    switch (rng() % 5)
    {
      case 0: return replication::buildAddComponent(uuid, rng() % 2 ? "RigidBody" : "Box");
      case 1: return removeByType(uuid, rng() % 2 ? "RigidBody" : "Collider");
      case 2: return replication::buildBatch({ replication::buildRenameObject(uuid, "Batched"),
                                               replication::buildRemoveObject(other) });
      default: return replication::buildRenameObject(uuid, "Name " + std::to_string(rng() % 100));
    }
  }

  nlohmann::json randomCreatingEdit(const uuids::uuid& uuid, const uuids::uuid& prefab, const bool crowded,
                                    const std::vector<nlohmann::json>& deleted, std::mt19937& rng)
  {
    const auto kind = rng() % 3;
    if (kind == 0 && !deleted.empty())
    {
      return deleted[rng() % deleted.size()];
    }

    if (crowded)
    {
      return replication::buildRenameObject(uuid, "Crowded " + std::to_string(rng() % 100));
    }

    return kind == 1 ? replication::buildDuplicateObject(uuid) : replication::buildInstantiatePrefab(prefab);
  }

  // An edit chosen from what this editor's view holds, which may be behind the server.
  nlohmann::json randomEdit(const ObjectManager& view, std::mt19937& rng, const uuids::uuid& prefab,
                            std::vector<nlohmann::json>& deleted)
  {
    const auto& objects = view.getAllObjects();
    if (objects.size() < 4)
    {
      return replication::buildAddObject("Seeded");
    }

    const auto target = objects[rng() % objects.size()];
    const auto uuid = target->getUUID();
    const auto other = objects[rng() % objects.size()]->getUUID();

    if (rng() % 4 == 0)
    {
      return randomCreatingEdit(uuid, prefab, objects.size() >= 30, deleted, rng);
    }

    const auto edit = rng() % 2 ? randomTreeEdit(uuid, other, rng) : randomObjectEdit(uuid, other, rng);
    if (edit.at("op") == "removeSubtree" && !target->getParent())
    {
      deleted.push_back(replication::buildRestoreObject(target->serialize(), nullptr, rng() % 3));
    }

    return edit;
  }
}

TEST(EditBroadcastTest, TwoEditorsWithInterleavedEditsConverge)
{
  Session session;
  const auto prefab = fixedUUID();
  const nlohmann::json body = session.parent->serialize();
  session.assets.registerAsset({ .uuid = prefab, .type = AssetType::Prefab, .path = "Crate", .body = body.dump() });
  std::vector<nlohmann::json> deleted;
  const std::array views = { session.viewA.get(), session.viewB.get() };
  std::array<std::deque<net::Message>, 2> inboxes;
  std::mt19937 rng(1234);
  int applied = 0;
  int refused = 0;
  std::map<std::string, int> appliedOps;

  const auto deliver = [&](const std::size_t index) {
    while (!inboxes[index].empty())
    {
      receive(*views[index], inboxes[index].front());
      inboxes[index].pop_front();
    }
  };

  for (int i = 0; i < 200; ++i)
  {
    const std::size_t editor = rng() % 2;
    const auto edit = randomEdit(*views[editor], rng, prefab, deleted);
    const auto sent = serverHandles(session.server, edit, &session.assets);
    ++(sent.empty() ? refused : applied);
    if (!sent.empty())
    {
      ++appliedOps[edit.at("op").get<std::string>()];
    }

    for (auto& inbox : inboxes)
    {
      inbox.insert(inbox.end(), sent.begin(), sent.end());
    }

    for (std::size_t index = 0; index < views.size(); ++index)
    {
      if (rng() % 4 == 0)
      {
        deliver(index);
      }
    }
  }

  deliver(0);
  deliver(1);

  EXPECT_GT(applied, 80);
  EXPECT_GT(refused, 0);
  for (const auto* op : { "duplicateObject", "instantiatePrefab", "restoreObject" })
  {
    EXPECT_GT(appliedOps[op], 0) << op;
  }

  const auto expected = canonical(*session.server.objectManager);
  EXPECT_TRUE(sameScene(expected, canonical(*session.viewA)));
  EXPECT_TRUE(sameScene(expected, canonical(*session.viewB)));
}
