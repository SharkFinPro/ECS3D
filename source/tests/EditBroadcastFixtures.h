#ifndef EDITBROADCASTFIXTURES_H
#define EDITBROADCASTFIXTURES_H

#include <gtest/gtest.h>

#include "EditBroadcast.h"
#include "LogEntry.h"
#include "TestScene.h"
#include "assets/AssetRegistry.h"
#include "objects/Object.h"
#include "objects/ObjectManager.h"
#include "objects/components/Transform.h"

#include <Protocol.h>
#include <algorithm>
#include <cmath>
#include <cstddef>
#include <memory>
#include <nlohmann/json.hpp>
#include <string>
#include <uuid.h>
#include <vector>

namespace editBroadcastFixtures {
  using fixtures::transformOf;
  using replication::SceneEditResult;

  inline std::string componentKind(const nlohmann::json& component)
  {
    auto kind = component.at("type").dump();
    if (component.contains("subType"))
    {
      kind += component.at("subType").dump();
    }

    return kind;
  }

  inline void sortComponents(nlohmann::json& object)
  {
    auto& components = object.at("components");
    std::sort(components.begin(), components.end(), [](const nlohmann::json& a, const nlohmann::json& b) {
      return componentKind(a) < componentKind(b);
    });

    for (auto& child : object.at("children"))
    {
      sortComponents(child);
    }
  }

  inline nlohmann::json canonical(const ObjectManager& manager)
  {
    auto objects = manager.serialize().at("objects");
    for (auto& object : objects)
    {
      sortComponents(object);
    }

    return objects;
  }

  // Equal in shape and order, with numbers compared to a tolerance: transforms go through matrix math.
  inline bool sameScene(const nlohmann::json& a, const nlohmann::json& b)
  {
    if (a.is_number() && b.is_number())
    {
      return std::abs(a.get<double>() - b.get<double>()) <= 1e-4 * std::max(1.0, std::abs(a.get<double>()));
    }

    if (a.type() != b.type() || a.size() != b.size())
    {
      return false;
    }

    if (a.is_object())
    {
      for (auto it = a.begin(); it != a.end(); ++it)
      {
        if (!b.contains(it.key()) || !sameScene(it.value(), b.at(it.key())))
        {
          return false;
        }
      }

      return true;
    }

    if (a.is_array())
    {
      for (std::size_t i = 0; i < a.size(); ++i)
      {
        if (!sameScene(a[i], b[i]))
        {
          return false;
        }
      }

      return true;
    }

    return a == b;
  }

  inline std::unique_ptr<ObjectManager> joinView(const fixtures::Scene& server)
  {
    net::Message snapshot(net::MessageType::snapshot);
    server.objectManager->pack(snapshot);

    auto view = std::make_unique<ObjectManager>(server.componentRegistry);
    net::MessageReader reader(snapshot);
    view->unpack(reader);

    return view;
  }

  // What ServerApp::handleSceneEdit puts on the wire for an edit it does not re-snapshot; empty when refused.
  inline std::vector<net::Message> serverHandles(const fixtures::Scene& server, const nlohmann::json& edit,
                                                 const AssetRegistry* assets = nullptr)
  {
    const auto plan = replication::planSceneEdit(edit);
    if (plan.broadcast == replication::Broadcast::snapshot)
    {
      ADD_FAILURE() << "not broadcast: " << edit.dump();
      return {};
    }

    if (replication::applySceneEdit(*server.objectManager, plan.edit, assets) != SceneEditResult::applied)
    {
      return {};
    }

    if (plan.broadcast == replication::Broadcast::createdObjects)
    {
      const auto created = replication::buildCreatedObjectMessages(*server.objectManager, plan.edit);
      EXPECT_TRUE(created.has_value());

      return created.value_or(std::vector<net::Message>{});
    }

    std::vector<net::Message> sent = { replication::buildSceneEditMessage(plan.edit) };
    for (auto& message : replication::buildAddedScriptEdits(*server.objectManager, plan.edit))
    {
      sent.push_back(std::move(message));
    }

    return sent;
  }

  inline void receive(ObjectManager& view, const net::Message& message)
  {
    if (message.getType() == net::MessageType::sceneEdit)
    {
      EXPECT_EQ(replication::applyReplayedEdit(view, message, nullptr, LogCategory::client), SceneEditResult::applied);
      return;
    }

    if (message.getType() == net::MessageType::objectComponentsChanged)
    {
      replication::applyObjectComponentsChanged(view, message);
      return;
    }

    EXPECT_EQ(replication::applyComponentEdit(view, message), replication::ComponentEditResult::applied);
  }

  // A server holding a rotated, scaled parent with a child and grandchild, and two views that joined it.
  struct Session {
    fixtures::Scene server;
    std::shared_ptr<Object> parent;
    std::shared_ptr<Object> child;
    std::shared_ptr<Object> grandchild;
    std::shared_ptr<Object> other;
    std::unique_ptr<ObjectManager> viewA;
    std::unique_ptr<ObjectManager> viewB;
    AssetRegistry assets;

    Session()
    {
      parent = addObject(server, "Parent", { 1.0f, 2.0f, 3.0f }, { 2.0f, 3.0f, 0.5f });
      transformOf(parent)->setRotation({ 20.0f, 35.0f, 50.0f });
      child = addChildObject(server, "Child", parent);
      transformOf(child)->setPosition({ 4.0f, -1.0f, 2.0f });
      transformOf(child)->setRotation({ 10.0f, 0.0f, 15.0f });
      grandchild = addChildObject(server, "Grandchild", child);
      transformOf(grandchild)->setPosition({ 0.5f, 0.5f, 0.5f });
      other = addObject(server, "Other", { -3.0f, 0.0f, 1.0f });
      viewA = joinView(server);
      viewB = joinView(server);
    }

    // Sends one edit through the server to both views and checks all three agree.
    void replayed(const nlohmann::json& edit) const
    {
      SCOPED_TRACE(edit.dump());
      const auto before = canonical(*server.objectManager);
      const auto sent = serverHandles(server, edit, &assets);
      ASSERT_FALSE(sent.empty());
      EXPECT_FALSE(sameScene(before, canonical(*server.objectManager))) << "the edit changed nothing";

      for (const auto& view : { viewA.get(), viewB.get() })
      {
        for (const auto& message : sent)
        {
          receive(*view, message);
        }

        EXPECT_TRUE(sameScene(canonical(*server.objectManager), canonical(*view)))
          << canonical(*server.objectManager).dump() << "\n" << canonical(*view).dump();
      }
    }
  };
}

#endif //EDITBROADCASTFIXTURES_H
