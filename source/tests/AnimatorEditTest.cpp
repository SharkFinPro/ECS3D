#include <gtest/gtest.h>

#include "TestScene.h"
#include "Replication.h"
#include "WireTypes.h"
#include "edits/EditCommand.h"
#include "edits/EditHistory.h"
#include "objects/Object.h"
#include "objects/ObjectManager.h"
#include "objects/components/Animator.h"
#include "objects/components/Transform.h"

#include <Protocol.h>
#include <glm/vec3.hpp>
#include <nlohmann/json.hpp>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <memory>
#include <optional>
#include <string>
#include <vector>
#include <uuid.h>

namespace {
  const uuids::uuid walk = uuids::uuid::from_string("01234567-89ab-4def-8123-456789abcdef").value();
  const uuids::uuid run = uuids::uuid::from_string("123e4567-e89b-12d3-a456-426614174000").value();

  std::vector<std::uint8_t> bytesOf(const net::Message& message)
  {
    const auto bytes = message.bytes();

    return { bytes.begin(), bytes.end() };
  }

  void expectAuthored(const Animator& animator, const uuids::uuid& clip, const float speed, const bool playOnStart,
                      const bool loop)
  {
    EXPECT_EQ(animator.getClip(), clip);
    EXPECT_EQ(animator.getSpeed(), speed);
    EXPECT_EQ(animator.getPlayOnStart(), playOnStart);
    EXPECT_EQ(animator.getLoop(), loop);
  }

  // A running server's scene and an editor's view of it, each holding the same object with an Animator. The view
  // is never started, as in the editor, so its history reads the values it was sent.
  struct Sides {
    fixtures::Scene server = fixtures::makeScene();
    fixtures::Scene view = fixtures::makeScene();
    std::shared_ptr<Object> object = fixtures::addObject(server, "Hero");
    std::shared_ptr<Animator> animator = std::make_shared<Animator>();
    std::shared_ptr<Animator> viewed = std::make_shared<Animator>();

    Sides()
    {
      object->addComponent(animator);

      const auto viewObject = std::make_shared<Object>("Hero", object->getUUID());
      view.objectManager->addObject(viewObject);
      viewObject->addComponent(viewed);

      server.objectManager->start();
      animator->play(run, 0.5f, 0.25f, 42);
    }

    // Applies an editor's message on the server and what that broadcasts on the view.
    void deliver(const net::Message& edit) const
    {
      std::optional<net::Message> broadcast;
      ASSERT_EQ(replication::applyEditorComponentEdit(*server.objectManager, edit, broadcast),
                replication::ComponentEditResult::applied);
      ASSERT_TRUE(broadcast.has_value());
      ASSERT_EQ(replication::applyComponentEdit(*view.objectManager, *broadcast),
                replication::ComponentEditResult::applied);
    }
  };

  // An Animator edit written by hand, so that it can carry what no component would hold.
  net::Message animatorEdit(const uuids::uuid& target, const float speed, const AnimationState& state)
  {
    net::Message edit(net::MessageType::editComponent);
    edit.writeString(uuids::to_string(target));
    edit.write(ComponentType::animator);
    edit.write(walk);
    edit.write(false);
    edit.write(speed);
    edit.write(false);
    edit.write(std::uint8_t{ 1 });
    packAnimationState(edit, state);

    return edit;
  }
}

TEST(AnimatorEdit, AnUndoAndARedoChangeTheAuthoredFieldsAndKeepTheRunningState)
{
  const Sides sides;
  const auto running = sides.animator->getState();

  const auto before = sides.viewed->serialize();
  sides.viewed->setClip(walk);
  sides.viewed->setSpeed(2.0f);
  sides.viewed->setPlayOnStart(false);
  sides.viewed->setLoop(false);
  const auto after = sides.viewed->serialize();
  ASSERT_NE(before, after);

  edits::EditHistory history;
  history.record(edits::EditCommand::componentEdit(sides.object->getUUID(), before, after));
  sides.deliver(replication::buildComponentEdit(sides.object->getUUID(), sides.viewed));
  expectAuthored(*sides.animator, walk, 2.0f, false, false);

  const auto undone = history.undo(*sides.view.objectManager);
  ASSERT_TRUE(undone.ok());
  sides.deliver(*undone.messagePayload);
  expectAuthored(*sides.animator, uuids::uuid{}, 1.0f, true, true);
  expectAuthored(*sides.viewed, uuids::uuid{}, 1.0f, true, true);
  EXPECT_EQ(sides.animator->getState(), running);
  EXPECT_EQ(sides.viewed->getState(), running);

  const auto redone = history.redo(*sides.view.objectManager);
  ASSERT_TRUE(redone.ok());
  sides.deliver(*redone.messagePayload);
  expectAuthored(*sides.animator, walk, 2.0f, false, false);
  expectAuthored(*sides.viewed, walk, 2.0f, false, false);
  EXPECT_EQ(sides.animator->getState(), running);
  EXPECT_EQ(sides.viewed->getState(), running);
}

TEST(AnimatorEdit, ALayerEditKeepsEveryLayersPlayingState)
{
  const Sides sides;
  sides.animator->setLayers({ { .maskBone = "spine" }, { .maskBone = "head" } });
  sides.animator->playOnLayer(1, walk, 0.5f, 0.25f, false, 43);
  sides.animator->playOnLayer(2, run, 0.25f, 0.5f, true, 44);
  const auto first = sides.animator->getLayerState(1);
  const auto second = sides.animator->getLayerState(2);

  sides.viewed->setLayers({ { .maskBone = "spine", .weight = 0.5f }, { .maskBone = "head" } });
  sides.deliver(replication::buildComponentEdit(sides.object->getUUID(), sides.viewed));

  for (const auto& animator : { sides.animator, sides.viewed })
  {
    EXPECT_EQ(animator->getLayers()->front().weight, 0.5f);
    EXPECT_EQ(animator->getLayerState(1), first);
    EXPECT_EQ(animator->getLayerState(2), second);
  }

  // A removed layer takes only its own state with it.
  sides.viewed->setLayers({ { .maskBone = "spine" } });
  sides.deliver(replication::buildComponentEdit(sides.object->getUUID(), sides.viewed));

  EXPECT_EQ(sides.animator->getLayerState(1), first);
  EXPECT_EQ(sides.animator->getLayerState(2), AnimationState{});
}

TEST(AnimatorEdit, AStaleStateIsDroppedAndAFadeRaisedThisTickStaysProtected)
{
  const Sides sides;
  const auto running = sides.animator->getState();
  AnimationState stale;
  stale.clip = walk;
  stale.sequence = 9;

  sides.deliver(animatorEdit(sides.object->getUUID(), 3.0f, stale));

  EXPECT_EQ(sides.animator->getClip(), walk);
  EXPECT_EQ(sides.animator->getSpeed(), 3.0f);
  EXPECT_FALSE(sides.animator->getPlayOnStart());
  EXPECT_FALSE(sides.animator->getLoop());
  EXPECT_EQ(sides.animator->getState(), running);
  EXPECT_EQ(sides.viewed->getState(), running);

  // The edit left the component's note of the raised sequence, so the fade time survives.
  sides.animator->setSpeed(2.0f, 42, 0.25f, 1.0f);
  EXPECT_EQ(sides.animator->getState().blendSeconds, 0.5f);
}

TEST(AnimatorEdit, ARefusedEditChangesAndBroadcastsNothing)
{
  const Sides sides;
  const auto running = sides.animator->getState();

  AnimationState badState;
  badState.blendSeconds = std::numeric_limits<float>::quiet_NaN();

  for (const auto& edit : { animatorEdit(sides.object->getUUID(), 11.0f, AnimationState{}),
                            animatorEdit(sides.object->getUUID(), 2.0f, badState) })
  {
    std::optional<net::Message> broadcast = edit;
    EXPECT_EQ(replication::applyEditorComponentEdit(*sides.server.objectManager, edit, broadcast),
              replication::ComponentEditResult::malformedPayload);
    EXPECT_FALSE(broadcast.has_value());
    // Each differs from what the payloads carry.
    expectAuthored(*sides.animator, uuids::uuid{}, 1.0f, true, true);
    EXPECT_EQ(sides.animator->getState(), running);
  }
}

TEST(AnimatorEdit, AnotherComponentsEditIsBroadcastAsItWasSent)
{
  const Sides sides;
  const auto transform = fixtures::transformOf(sides.object);
  transform->setPosition({ 1, 2, 3 });
  auto edit = replication::buildComponentEdit(sides.object->getUUID(), transform);
  // A trailing byte, which rebuilding the message from the component would lose.
  edit.write(std::uint8_t{ 7 });

  std::optional<net::Message> broadcast;
  ASSERT_EQ(replication::applyEditorComponentEdit(*sides.server.objectManager, edit, broadcast),
            replication::ComponentEditResult::applied);
  ASSERT_TRUE(broadcast.has_value());
  EXPECT_EQ(broadcast->getType(), edit.getType());
  EXPECT_EQ(bytesOf(*broadcast), bytesOf(edit));
}
