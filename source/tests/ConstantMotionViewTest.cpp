#include <gtest/gtest.h>

#include "ConstantMotionServer.h"
#include "Replication.h"
#include "StructuralChanges.h"
#include "TransformInterpolator.h"
#include "WireTypes.h"
#include "bindings/BindingContext.h"
#include "bindings/ConstantMotionBindings.h"

namespace {
  using fixtures::expectNear;
  using fixtures::MotionFrame;
  using fixtures::MotionServer;
  using fixtures::transformOf;

  // A view as the client and editor run one, on a clock that moves a tick a frame.
  struct View {
    fixtures::Scene scene = fixtures::makeScene();
    double time = 100.0;
    TransformInterpolator interpolator{[this] { return time; }};
    ViewObjectIds ids;
    uuids::uuid moverId;

    explicit View(MotionServer& server) : moverId(server.mover->getUUID())
    {
      join(server);
    }

    // What a view gets on joining, and what every view gets when the server snapshots a running scene.
    void join(MotionServer& server)
    {
      interpolator.beforeApply(net::Message(net::MessageType::snapshot));
      scene = fixtures::makeScene();

      net::Message snapshot(net::MessageType::snapshot);
      server.scene.objectManager->pack(snapshot);
      net::MessageReader reader(snapshot);
      scene.objectManager->unpack(reader);
      status(SceneStatus::running);

      const auto published = server.stream.buildMotionSegments(server.runner.publishedSegments(), server.tick);
      deliver({ server.stream.objectIdTable(), published, std::nullopt, server.tick });
    }

    void status(const SceneStatus value)
    {
      interpolator.beforeApply(replication::buildSceneStatus(value));
    }

    void deliver(const MotionFrame& sent)
    {
      if (sent.ids)
      {
        ids.receive(*sent.ids);
      }

      if (sent.segments)
      {
        interpolator.beforeApply(*sent.segments);
        interpolator.receiveMotion(*scene.objectManager, *sent.segments, ids);
      }

      if (sent.delta)
      {
        interpolator.receive(*scene.objectManager, *sent.delta, ids);
      }
    }

    void show(const MotionFrame& sent)
    {
      time += fixtures::motionTickSeconds;
      deliver(sent);
      interpolator.update();
      interpolator.showMotion(*scene.objectManager);
    }

    // A frame in which nothing arrives.
    void idle()
    {
      time += fixtures::motionTickSeconds;
      interpolator.update();
      interpolator.showMotion(*scene.objectManager);
    }

    [[nodiscard]] std::shared_ptr<Transform> transform() const
    {
      return transformOf(scene.objectManager->getObjectByUUID(moverId));
    }

    [[nodiscard]] glm::vec3 position() const
    {
      return transform()->getLocalPosition();
    }
  };

  void run(MotionServer& server, View& view, const int frames)
  {
    for (int i = 0; i < frames; ++i)
    {
      view.show(server.frame());
    }
  }

  // The default delay draws this far behind the newest delta.
  constexpr float delayTicks = 3.6f;
}

TEST(ConstantMotionView, TwoViewsAndALateJoinerAgree)
{
  MotionServer server;
  View first(server);
  View second(server);

  for (int i = 0; i < 100; ++i)
  {
    const auto sent = server.frame();
    first.show(sent);
    second.show(sent);
  }

  View late(server);
  late.time = first.time;

  for (int i = 0; i < 100; ++i)
  {
    const auto sent = server.frame();
    first.show(sent);
    second.show(sent);
    late.show(sent);
  }

  EXPECT_NEAR(first.position().x, 200.0f - delayTicks, 0.01f);
  EXPECT_EQ(second.position(), first.position());
  expectNear(late.position(), first.position(), 0.01f);
}

TEST(ConstantMotionView, AnEditMidRunNeverMovesAViewOffTheTruePath)
{
  MotionServer server;
  View view(server);
  run(server, view, 30);

  const float corner = server.position().x;
  server.motion->setVelocity({ 0, 60, 0 });

  for (int i = 0; i < 30; ++i)
  {
    view.show(server.frame());

    const auto shown = view.position();
    const bool before = std::abs(shown.y) < 1e-3f && shown.x <= corner + 1e-3f;
    const bool after = std::abs(shown.x - corner) < 1e-3f && shown.y >= 0.0f;
    ASSERT_TRUE(before || after) << i << ": " << shown.x << ", " << shown.y;
  }

  EXPECT_NEAR(view.position().y, 30.0f - delayTicks, 0.01f);
}

// A script writes after the motion step, and its change reaches views as a component edit and then a segment.
TEST(ConstantMotionView, AScriptsChangeMidRunCarriesOnFromThePoseWithANewSegment)
{
  MotionServer server;
  View view(server);
  run(server, view, 30);
  BindingContext::setObjectManager(server.scene.objectManager.get());
  const auto bindings = ConstantMotionBindingsProvider::getBindings();
  const auto id = uuids::to_string(server.mover->getUUID());

  const auto changed = server.frame([&] { bindings.setVelocity(id.c_str(), 0.0f, 60.0f, 0.0f); });
  const float corner = server.position().x;
  EXPECT_NEAR(corner, 31.0f, 0.01f);
  EXPECT_TRUE(changed.segments.has_value());

  std::vector<net::Message> sent;
  replicateStructuralChanges(
    server.scene.objectManager.get(), BindingContext::takeComponentEdits, BindingContext::takeMoves,
    BindingContext::takeSpawned, BindingContext::takeDestroyed, BindingContext::takeStructuralComponentChanges,
    [&sent](const net::Message& message) { sent.push_back(message); },
    [](const std::vector<uuids::uuid>&, const std::vector<uuids::uuid>&) {});
  ASSERT_EQ(sent.size(), 1u);
  view.interpolator.beforeApply(sent[0]);
  ASSERT_EQ(replication::applyComponentEdit(*view.scene.objectManager, sent[0]),
            replication::ComponentEditResult::applied);
  view.show(changed);

  for (int i = 1; i <= 30; ++i)
  {
    view.show(server.frame());
    expectNear(server.position(), { corner, static_cast<float>(i), 0 }, 0.01f);

    const auto shown = view.position();
    const bool before = std::abs(shown.y) < 1e-3f && shown.x <= corner + 1e-3f;
    const bool after = std::abs(shown.x - corner) < 1e-3f && shown.y >= 0.0f;
    ASSERT_TRUE(before || after) << i << ": " << shown.x << ", " << shown.y;
  }

  EXPECT_NEAR(view.position().y, 30.0f - delayTicks, 0.01f);
  BindingContext::setObjectManager(nullptr);
}

TEST(ConstantMotionView, AMotionThatIsRemovedOrZeroedLeavesViewsAtTheServersPose)
{
  for (const bool removed : { true, false })
  {
    MotionServer server;
    View view(server);
    run(server, view, 30);

    if (removed)
    {
      server.mover->removeComponent(server.motion);
    }
    else
    {
      server.motion->setVelocity(glm::vec3(0));
    }

    run(server, view, 30);

    expectNear(view.position(), server.position(), 1e-4f);
  }
}

TEST(ConstantMotionView, ScaleWritesBlendUnderTheMotionAndAWriterTakesTheObjectOver)
{
  MotionServer server;
  View view(server);
  run(server, view, 30);

  view.show(server.frame([&] { transformOf(server.mover)->setScale({ 2, 2, 2 }); }));
  run(server, view, 10);

  EXPECT_EQ(view.transform()->getLocalScale(), glm::vec3(2));
  EXPECT_NEAR(view.position().x, 41.0f - delayTicks, 0.01f);

  for (int i = 0; i < 20; ++i)
  {
    view.show(server.frame([&] { transformOf(server.mover)->setPosition({ 0, static_cast<float>(i), 0 }); }));
  }

  EXPECT_NEAR(view.position().y, 19.0f - delayTicks, 0.1f);

  run(server, view, 21);

  expectNear(view.position(), { 21.0f - delayTicks, 19, 0 }, 0.01f);
}

TEST(ConstantMotionView, APauseHoldsViewsAndTheMotionCarriesOnAfterItWithoutSteppingBack)
{
  MotionServer server;
  View view(server);
  run(server, view, 30);

  server.status = SceneStatus::paused;
  server.runner.pause(server.tick);
  view.status(SceneStatus::paused);
  const auto held = view.position();
  run(server, view, 100);
  EXPECT_EQ(view.position(), held);

  server.status = SceneStatus::running;
  server.runner.resume(server.tick);
  view.join(server);

  float previous = view.position().x;
  EXPECT_NEAR(previous, 30.0f, 1e-3f);
  for (int i = 0; i < 20; ++i)
  {
    view.show(server.frame());

    const float x = view.position().x;
    ASSERT_GE(x, previous - 1e-3f) << i;
    ASSERT_LE(x, previous + 1.001f) << i;
    previous = x;
  }

  EXPECT_NEAR(previous, 50.0f - delayTicks, 0.01f);
}

TEST(ConstantMotionView, AViewForgetsTheSegmentsOfAnObjectDeletedWhilePaused)
{
  MotionServer server;
  View view(server);
  run(server, view, 10);
  ASSERT_EQ(view.interpolator.queuedMotionCount(), 1u);

  // Nothing is drawn while paused, and an undo could bring the object back before the scene runs.
  view.status(SceneStatus::paused);
  view.scene.objectManager->removeObject(view.scene.objectManager->getObjectByUUID(view.moverId));
  view.scene.objectManager->deleteObjectsMarkedForDeletion();
  view.interpolator.showMotion(*view.scene.objectManager);

  EXPECT_EQ(view.interpolator.queuedMotionCount(), 0u);
}

TEST(ConstantMotionView, AReparentNeverDrawsTheOldSpaceUnderTheNewParent)
{
  for (const bool scriptMove : { false, true })
  {
    for (const float offset : { 0.0f, 100.0f })
    {
      MotionServer server;
      const auto carrier = fixtures::addObject(server.scene, "Carrier", { offset, 0, 0 });
      View view(server);
      run(server, view, 30);

      const auto viewCarrier = view.scene.objectManager->getObjectByUUID(carrier->getUUID());
      const auto viewMover = view.scene.objectManager->getObjectByUUID(view.moverId);
      const auto worldX = [&] {
        return view.position().x + (viewMover->getParent() ? offset : 0.0f);
      };

      float previous = worldX();
      for (int i = 0; i < 20; ++i)
      {
        const bool moving = i == 0;
        const auto move = [&] {
          if (moving)
          {
            server.scene.objectManager->moveObject(server.mover, carrier, true);
          }
        };
        // A script moves after the motion step, an editor's message arrives before it.
        const auto sent = scriptMove ? server.frame(move) : server.frame([] {}, move);

        if (moving)
        {
          view.scene.objectManager->moveObject(viewMover, viewCarrier, true);
          if (scriptMove)
          {
            // A script's move also sends the server's transform.
            const auto edit = replication::buildComponentEdit(view.moverId, transformOf(server.mover));
            view.interpolator.beforeApply(edit);
            static_cast<void>(replication::applyComponentEdit(*view.scene.objectManager, edit));
          }
        }

        view.show(sent);

        ASSERT_GE(worldX(), previous - 1e-3f) << scriptMove << " " << offset << " " << i;
        ASSERT_LE(worldX(), previous + delayTicks + 1.001f) << scriptMove << " " << offset << " " << i;
        previous = worldX();
      }

      EXPECT_NEAR(previous, 50.0f - delayTicks, 0.01f) << scriptMove << " " << offset;
    }
  }
}

TEST(ConstantMotionView, AnObjectBeingEditedIsLeftAloneAndSettlingGivesTheNewestPose)
{
  MotionServer server;
  View view(server);
  run(server, view, 30);
  ASSERT_NEAR(view.position().x, 30.0f - delayTicks, 0.01f);

  view.interpolator.settle();
  EXPECT_NEAR(view.position().x, 30.0f, 0.01f);

  view.interpolator.setEditedObjects({ view.moverId });
  view.transform()->setPosition({ -5, 0, 0 });
  run(server, view, 5);
  view.interpolator.settle();
  EXPECT_EQ(view.position(), glm::vec3(-5, 0, 0));

  view.interpolator.setEditedObjects({});
  run(server, view, 1);
  EXPECT_NEAR(view.position().x, 36.0f - delayTicks, 0.01f);
}

TEST(ConstantMotionView, MoversStopSoonAfterTheServerGoesQuiet)
{
  MotionServer server;
  View view(server);
  run(server, view, 30);

  for (int i = 0; i < 60; ++i)
  {
    view.idle();
  }

  const float lead = static_cast<float>(TransformInterpolator::maxMotionLead) / fixtures::motionTickSeconds;
  EXPECT_NEAR(view.position().x, 30.0f + lead, 0.01f);
}

TEST(ConstantMotionView, ALostConnectionStopsMoversWhereTheyAre)
{
  MotionServer server;
  View view(server);
  run(server, view, 30);
  const auto held = view.position();

  view.interpolator.stopMotion();
  view.idle();
  view.idle();

  EXPECT_EQ(view.position(), held);
}

TEST(ConstantMotionView, AnEndingIsNotDrawnOverANewerDelta)
{
  MotionServer server;
  View view(server);
  view.interpolator.setDelay(0.0);
  run(server, view, 10);

  // Two ticks drained in one frame: the motion ends, then something moves the object.
  server.mover->removeComponent(server.motion);
  view.deliver(server.frame());
  view.deliver(server.frame([&] { transformOf(server.mover)->setPosition({ 0, 5, 0 }); }));
  view.interpolator.showMotion(*view.scene.objectManager);

  EXPECT_EQ(view.position(), glm::vec3(0, 5, 0));
}

TEST(ConstantMotionView, ATransformEditHoldsTheObjectUntilTheAnswerIsDrawn)
{
  MotionServer server;
  View view(server);
  run(server, view, 30);

  // Another component's edit holds nothing.
  view.interpolator.noteEditSent(view.moverId, ComponentType::constantMotion);
  run(server, view, 1);
  ASSERT_NEAR(view.position().x, 31.0f - delayTicks, 0.01f);

  view.transform()->setPosition({ -5, 0, 0 });
  view.interpolator.noteEditSent(view.moverId, ComponentType::transform);
  run(server, view, 5);
  ASSERT_EQ(view.position(), glm::vec3(-5, 0, 0));

  const auto answer = server.frame([] {}, [&] { transformOf(server.mover)->setPosition({ -5, 0, 0 }); });
  const auto echo = replication::buildComponentEdit(view.moverId, transformOf(server.mover));
  view.interpolator.beforeApply(echo);
  static_cast<void>(replication::applyComponentEdit(*view.scene.objectManager, echo));
  view.show(answer);

  for (int i = 0; i < 30; ++i)
  {
    view.show(server.frame());
    // Never back on the path from before the edit, which was past x = 30 by now.
    ASSERT_LE(view.position().x, server.position().x + 1e-3f) << i;
  }

  EXPECT_NEAR(view.position().x, server.position().x - delayTicks, 0.01f);
}

TEST(ConstantMotionView, SettlingForAnEditWritesOnlyTheObjectsItNames)
{
  MotionServer server;
  const auto other = fixtures::addObject(server.scene, "Other");
  const auto motion = std::make_shared<ConstantMotion>();
  motion->setVelocity({ 60, 0, 0 });
  other->addComponent(motion);
  View view(server);
  run(server, view, 30);

  view.interpolator.settle(std::vector{ view.moverId });

  const auto viewOther = view.scene.objectManager->getObjectByUUID(other->getUUID());
  EXPECT_NEAR(view.position().x, 30.0f, 0.01f);
  EXPECT_NEAR(transformOf(viewOther)->getLocalPosition().x, 30.0f - delayTicks, 0.01f);

  view.interpolator.settle();
  EXPECT_NEAR(transformOf(viewOther)->getLocalPosition().x, 30.0f, 0.01f);
}
