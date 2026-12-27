#include <gtest/gtest.h>

#include "AssetBroadcast.h"
#include "LogEntry.h"
#include "ProjectPacker.h"
#include "Replication.h"
#include "TestScene.h"
#include "assets/AssetRegistry.h"
#include "objects/Object.h"
#include "objects/ObjectManager.h"
#include "scenes/SceneAsset.h"
#include "scenes/SceneManager.h"

#include <Protocol.h>
#include <array>
#include <cstddef>
#include <cstdio>
#include <deque>
#include <memory>
#include <nlohmann/json.hpp>
#include <optional>
#include <random>
#include <string>
#include <uuid.h>
#include <vector>

namespace {
  using nlohmann::json;

  uuids::uuid numbered(const int number)
  {
    std::array<char, 37> text{};
    std::snprintf(text.data(), text.size(), "123e4567-e89b-12d3-a456-%012d", number);

    return uuids::uuid::from_string(text.data()).value();
  }

  const uuids::uuid mainScene = numbered(1);

  struct Project {
    std::shared_ptr<ComponentRegistry> components = fixtures::Scene().componentRegistry;
    AssetRegistry assets;
    SceneManager scenes;
    ProjectPacker packer{ &assets, &scenes, components, nullptr };

    [[nodiscard]] net::Message snapshot() const
    {
      net::Message message(net::MessageType::snapshot);
      packer.pack(message);

      return message;
    }

    // Records and scenes, keyed so that the registry's iteration order does not matter.
    [[nodiscard]] json state() const
    {
      json result = json::object();
      for (const auto& [uuid, record] : assets.getAssets())
      {
        result["assets"][uuids::to_string(uuid)] = { static_cast<int>(record.type), record.path, record.className,
                                                     record.body, record.displayName };
      }

      for (const auto& [uuid, scene] : scenes.getScenes())
      {
        result["scenes"][uuids::to_string(uuid)] = scene->serialize();
      }

      return result;
    }
  };

  json fileAsset(const std::string& type, const int number, const std::string& path)
  {
    return { { "assetType", type }, { "uuid", uuids::to_string(numbered(number)) }, { "path", path },
             { "className", type == "script" ? path : std::string{} } };
  }

  json namedAsset(const std::string& type, const int number, const std::string& name, const std::string& body)
  {
    return { { "assetType", type }, { "uuid", uuids::to_string(numbered(number)) }, { "name", name },
             { "body", body } };
  }

  std::string prefabBody(const std::string& objectName)
  {
    const fixtures::Scene scratch;

    return addObject(scratch, objectName)->serialize().dump();
  }

  std::string effectBody()
  {
    return R"({"version":1,"layers":[{"name":"Spark","rate":10.0}]})";
  }

  void load(Project& project)
  {
    ASSERT_TRUE(replication::applyAddAsset(project.assets, project.scenes, project.components,
                                           { { "assetType", "scene" }, { "uuid", uuids::to_string(mainScene) },
                                             { "name", "Main" } }));
    project.scenes.loadScene(project.scenes.getScene(mainScene));
  }

  void receive(Project& view, const net::Message& message)
  {
    if (message.getType() == net::MessageType::snapshot)
    {
      view.packer.unpack(message);
      return;
    }

    EXPECT_TRUE(replication::applyAssetBroadcast(view.assets, view.scenes, view.components, message,
                                                 LogCategory::client));
  }

  enum class Op { add, rename, remove };

  // What the app's apply does with one asset op, on the server or on the editor that sends it.
  bool apply(Project& project, const Op op, const json& edit)
  {
    switch (op)
    {
      case Op::add:
        return replication::applyAddAsset(project.assets, project.scenes, project.components, edit);
      case Op::rename:
        return replication::applyRenameAsset(project.assets, project.scenes, edit);
      default:
        return replication::applyRemoveAsset(project.assets, project.scenes, edit);
    }
  }

  // ServerApp's three asset handlers: the replay when the edit took, otherwise a snapshot.
  net::Message serverHandles(Project& server, const Op op, const json& edit)
  {
    std::optional<net::Message> change;
    if (op == Op::remove)
    {
      change = replication::removeAssetBroadcast(server.assets, edit);
    }

    if (!apply(server, op, edit))
    {
      return server.snapshot();
    }

    if (op == Op::add)
    {
      change = replication::addAssetBroadcast(server.assets, server.scenes, edit);
    }
    else if (op == Op::rename)
    {
      change = replication::renameAssetBroadcast(server.assets, edit);
    }

    return change ? *change : server.snapshot();
  }

  struct Session {
    Project server;
    Project viewA;
    Project viewB;

    Session()
    {
      load(server);
      viewA.packer.unpack(server.snapshot());
      viewB.packer.unpack(server.snapshot());
    }

    void replayed(const Op op, const json& edit)
    {
      SCOPED_TRACE(edit.dump());
      const auto before = server.state();
      const auto message = serverHandles(server, op, edit);
      ASSERT_NE(message.getType(), net::MessageType::snapshot);
      EXPECT_NE(server.state(), before) << "the edit changed nothing";

      for (auto* view : { &viewA, &viewB })
      {
        receive(*view, message);
        EXPECT_EQ(view->state(), server.state());
      }
    }
  };

  // Two editors whose messages from the server wait in an inbox until delivered.
  struct DelayedSession {
    Session session;
    std::array<Project*, 2> views{ &session.viewA, &session.viewB };
    std::array<std::deque<net::Message>, 2> inboxes;

    void broadcast(const net::Message& message)
    {
      for (auto& inbox : inboxes)
      {
        inbox.push_back(message);
      }
    }

    void deliver(const std::size_t index)
    {
      while (!inboxes[index].empty())
      {
        receive(*views[index], inboxes[index].front());
        inboxes[index].pop_front();
      }
    }
  };

  std::vector<uuids::uuid> editableAssets(const Project& view)
  {
    std::vector<uuids::uuid> held;
    for (const auto& [uuid, record] : view.assets.getAssets())
    {
      if (uuid != mainScene)
      {
        held.push_back(uuid);
      }
    }

    return held;
  }

  struct AssetEdit {
    Op op;
    json edit;
  };

  AssetEdit randomEdit(const Project& view, std::mt19937& rng, int& number)
  {
    const std::string name = "Name " + std::to_string(rng() % 4);
    const auto held = editableAssets(view);

    switch (held.empty() ? rng() % 3 : rng() % 7)
    {
      case 0: return { Op::add, fileAsset("model", ++number, "models/" + name) };
      case 1: return { Op::add, namedAsset("prefab", ++number, "Prefab " + name, prefabBody("Crate")) };
      case 2: return { Op::add, namedAsset("scene", ++number, "Scene " + name, "") };
      case 3:
      case 4: return { Op::rename, replication::buildRenameAsset(held[rng() % held.size()], name) };
      default: return { Op::remove, replication::buildRemoveAsset(held[rng() % held.size()]) };
    }
  }
}

TEST(AssetBroadcastTest, ViewsMatchTheServerAfterEachAssetOp)
{
  Session session;
  const std::array adds = {
    fileAsset("model", 2, "models/a.obj"),
    fileAsset("texture", 3, "textures/a.png"),
    fileAsset("script", 4, "Spin"),
    namedAsset("prefab", 5, "Crate", prefabBody("Crate")),
    namedAsset("particleEffect", 6, "Sparks", effectBody()),
    namedAsset("scene", 7, "Level", "")
  };

  for (int number = 2; const auto& add : adds)
  {
    session.replayed(Op::add, add);
    session.replayed(Op::rename, replication::buildRenameAsset(numbered(number), "Renamed " + std::to_string(number)));
    ++number;
  }

  // Saving over a prefab's name keeps its uuid, whatever uuid the save carried.
  session.replayed(Op::add, namedAsset("prefab", 8, "Crate", prefabBody("Heavier")));

  for (int number = 2; number <= 7; ++number)
  {
    session.replayed(Op::remove, replication::buildRemoveAsset(numbered(number)));
  }
}

TEST(AssetBroadcastTest, ReplayingAnEditTheViewAlreadyMadeChangesNothing)
{
  Session session;
  const auto add = namedAsset("prefab", 2, "Crate", prefabBody("Crate"));
  ASSERT_TRUE(apply(session.viewA, Op::add, add));
  const auto version = session.viewA.assets.getVersion();

  receive(session.viewA, serverHandles(session.server, Op::add, add));
  EXPECT_EQ(session.viewA.assets.getVersion(), version);
  EXPECT_EQ(session.viewA.state(), session.server.state());

  // Removed here before the server's add and rename arrived: the rename is skipped, then the removal agrees.
  const auto rename = replication::buildRenameAsset(numbered(2), "Box");
  const auto renamed = serverHandles(session.server, Op::rename, rename);
  const auto remove = replication::buildRemoveAsset(numbered(2));
  ASSERT_TRUE(apply(session.viewA, Op::remove, remove));
  receive(session.viewA, renamed);
  receive(session.viewA, serverHandles(session.server, Op::remove, remove));
  EXPECT_EQ(session.viewA.state(), session.server.state());
}

TEST(AssetBroadcastTest, TheServersRecordReplacesOneTheViewMadeUnderTheSamePath)
{
  Session session;
  ASSERT_TRUE(apply(session.viewB, Op::add, fileAsset("model", 3, "models/a.obj")));

  session.replayed(Op::add, fileAsset("model", 2, "models/a.obj"));
  EXPECT_FALSE(session.viewB.assets.getByUUID(numbered(3)));
}

TEST(AssetBroadcastTest, ReplacingAScriptRecordKeepsWhatTheCompileSaidOfIt)
{
  Session session;
  session.replayed(Op::add, fileAsset("script", 2, "Spin"));
  ASSERT_TRUE(session.server.assets.setScriptKind(numbered(2), ScriptKind::Scene, true));
  ASSERT_TRUE(session.viewA.assets.setScriptKind(numbered(2), ScriptKind::Scene, true));
  session.server.assets.renameAsset(numbered(2), "Spinner");

  const auto change = replication::addAssetBroadcast(session.server.assets, session.server.scenes,
                                                     fileAsset("script", 2, "Spin"));
  ASSERT_TRUE(change);
  receive(session.viewA, *change);

  const auto* record = session.viewA.assets.getByUUID(numbered(2));
  ASSERT_NE(record, nullptr);
  EXPECT_EQ(record->displayName, "Spinner");
  EXPECT_EQ(record->scriptKind, ScriptKind::Scene);
  EXPECT_TRUE(record->hasPreview);
}

TEST(AssetBroadcastTest, AnAddedSceneHasTheSameNameContentAndUuidsOnEveryView)
{
  Session session;
  session.replayed(Op::add, namedAsset("scene", 2, "New Scene", ""));

  const fixtures::Scene scratch;
  addChildObject(scratch, "Child", addObject(scratch, "Root", { 1.0f, 2.0f, 3.0f }));
  const json body = { { "objects", scratch.objectManager->serialize().at("objects") } };

  // The sender already holds the scene when the server's message arrives.
  const auto add = namedAsset("scene", 3, "New Scene", body.dump());
  ASSERT_TRUE(apply(session.viewA, Op::add, add));
  session.replayed(Op::add, add);

  EXPECT_EQ(session.viewB.scenes.getScene(numbered(3))->getName(), "New Scene (2)");
  EXPECT_EQ(session.viewB.scenes.getScene(numbered(3))->getObjectManager()->getAllObjects().size(), 2u);
}

TEST(AssetBroadcastTest, RefusedEditsAndTerrainKeepTheSnapshot)
{
  Session session;
  auto& server = session.server;
  server.assets.registerAsset({ .uuid = numbered(2), .type = AssetType::Terrain,
                                .path = terrainAssetPath(numbered(2)) });
  ASSERT_TRUE(server.assets.getByUUID(numbered(2)));

  EXPECT_FALSE(replication::removeAssetBroadcast(server.assets, replication::buildRemoveAsset(numbered(2))));
  EXPECT_FALSE(replication::renameAssetBroadcast(server.assets, replication::buildRenameAsset(numbered(2), "Hill")));
  EXPECT_FALSE(replication::addAssetBroadcast(server.assets, server.scenes,
                                              fileAsset("terrain", 2, terrainAssetPath(numbered(2)))));
  EXPECT_TRUE(replication::removeAssetBroadcast(server.assets, replication::buildRemoveAsset(mainScene)));

  // The loaded scene cannot be removed, and an unknown asset cannot be renamed.
  EXPECT_EQ(serverHandles(server, Op::remove, replication::buildRemoveAsset(mainScene)).getType(),
            net::MessageType::snapshot);
  EXPECT_EQ(serverHandles(server, Op::rename, replication::buildRenameAsset(numbered(9), "Nothing")).getType(),
            net::MessageType::snapshot);
}

TEST(AssetBroadcastTest, TwoEditorsWithInterleavedAssetEditsConverge)
{
  DelayedSession delayed;
  std::mt19937 rng(1234);
  int number = 100;

  for (int i = 0; i < 300; ++i)
  {
    auto& view = *delayed.views[rng() % 2];
    const auto [op, edit] = randomEdit(view, rng, number);

    // As the editor does: it sends an add either way, a rename or removal only when it took here.
    if (apply(view, op, edit) || op == Op::add)
    {
      delayed.broadcast(serverHandles(delayed.session.server, op, edit));
    }

    for (std::size_t index = 0; index < delayed.views.size(); ++index)
    {
      if (rng() % 4 == 0)
      {
        delayed.deliver(index);
      }
    }
  }

  delayed.deliver(0);
  delayed.deliver(1);

  EXPECT_EQ(delayed.session.viewA.state(), delayed.session.server.state());
  EXPECT_EQ(delayed.session.viewB.state(), delayed.session.server.state());
}

TEST(AssetBroadcastTest, RenamingAnAssetInALargeProjectSendsUnderAKilobyte)
{
  Project server;
  load(server);
  const auto objects = server.scenes.getScene(mainScene)->getObjectManager();
  for (int i = 0; i < 5000; ++i)
  {
    objects->addObject(std::make_shared<Object>("Object " + std::to_string(i)));
  }

  ASSERT_TRUE(apply(server, Op::add, fileAsset("model", 2, "models/a.obj")));
  const auto message = serverHandles(server, Op::rename, replication::buildRenameAsset(numbered(2), "Box"));

  ASSERT_EQ(message.getType(), net::MessageType::renameAsset);
  EXPECT_LT(message.size(), 1024u);
  EXPECT_GT(server.snapshot().size(), 50u * 1024u);
}
