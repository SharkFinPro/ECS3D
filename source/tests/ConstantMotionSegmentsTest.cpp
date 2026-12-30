#include <gtest/gtest.h>

#include "ConstantMotionServer.h"
#include "WireTypes.h"

#include <limits>

namespace {
  using fixtures::expectNear;
  using fixtures::MotionFrame;
  using fixtures::MotionServer;
  using fixtures::transformOf;

  // A view that draws each motion at the server's newest tick.
  struct View {
    fixtures::Scene scene = fixtures::makeScene();
    ViewObjectIds ids;
    ViewMotion motion;
    uuids::uuid moverId;

    explicit View(MotionServer& server) : moverId(server.mover->getUUID())
    {
      join(server);
    }

    // What a view gets on joining.
    void join(MotionServer& server)
    {
      net::Message snapshot(net::MessageType::snapshot);
      server.scene.objectManager->pack(snapshot);
      net::MessageReader reader(snapshot);
      scene.objectManager->unpack(reader);

      const auto published = server.stream.buildMotionSegments(server.runner.publishedSegments(), server.tick);
      deliver({ server.stream.objectIdTable(), published, std::nullopt, server.tick });
    }

    [[nodiscard]] ViewMotion::Lookup targets() const
    {
      return [this](const uuids::uuid& uuid)
      {
        const auto object = scene.objectManager->getObjectByUUID(uuid);

        return object ? transformOf(object) : nullptr;
      };
    }

    void deliver(const MotionFrame& sent)
    {
      if (sent.ids)
      {
        ids.receive(*sent.ids);
      }

      if (sent.segments)
      {
        motion.receive(*sent.segments, ids, targets());
      }

      if (sent.delta)
      {
        replication::unpackStateDelta(*scene.objectManager, *sent.delta, ids);
      }
    }

    void draw(const double tick)
    {
      motion.prune(targets());
      motion.show(tick, fixtures::motionTickSeconds,
        [](const uuids::uuid&, Transform& transform, const MotionPose& pose, bool)
        {
          transform.setPosition(pose.position);
          transform.setRotation(pose.rotation);
        });
    }

    void show(const MotionFrame& sent)
    {
      deliver(sent);
      draw(static_cast<double>(sent.tick));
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

  const uuids::uuid someUuid = uuids::uuid::from_string("12345678-1234-1234-1234-123456789abc").value();
}

TEST(ConstantMotionSegments, AMotionAddsNoDeltaEntriesWhileAHandMovedObjectDoes)
{
  MotionServer server;
  const auto control = fixtures::addObject(server.scene, "Control");
  static_cast<void>(server.frame());

  int segmentMessages = 0;
  for (int i = 0; i < 100; ++i)
  {
    const auto sent = server.frame([&] { transformOf(control)->move({ 0, 1, 0 }); });
    ASSERT_EQ(server.entries(sent), std::set<std::string>{ uuids::to_string(control->getUUID()) });
    ASSERT_TRUE(sent.delta.has_value());
    segmentMessages += sent.segments ? 1 : 0;
  }

  EXPECT_EQ(segmentMessages, 0);
  EXPECT_NEAR(server.position().x, 101.0f, 1e-3f);

  // A write just before an object's first segment still goes out.
  transformOf(control)->setPosition({ 7, 0, 0 });
  const auto added = std::make_shared<ConstantMotion>();
  added->setVelocity({ 0, 0, 60 });
  control->addComponent(added);

  const auto sent = server.frame();
  EXPECT_TRUE(sent.segments.has_value());
  EXPECT_EQ(server.entries(sent), std::set<std::string>{ uuids::to_string(control->getUUID()) });
}

TEST(ConstantMotionSegments, AMotionThatIsRemovedOrZeroedLeavesViewsAtTheServersPose)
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
    EXPECT_NEAR(server.position().x, 30.0f, 1e-3f);
  }
}

TEST(ConstantMotionSegments, ScaleAndRotationWritesReachViewsAndTheMotionGoesOn)
{
  MotionServer server;
  View view(server);
  run(server, view, 30);

  const auto scaled = server.frame([&] { transformOf(server.mover)->setScale({ 2, 2, 2 }); });
  EXPECT_FALSE(scaled.segments.has_value());
  EXPECT_FALSE(server.entries(scaled).empty());
  view.show(scaled);
  run(server, view, 10);

  EXPECT_EQ(view.transform()->getLocalScale(), glm::vec3(2));
  EXPECT_NEAR(view.position().x, 41.0f, 0.01f);

  view.show(server.frame([&] { transformOf(server.mover)->setRotation({ 0, 0, 30 }); }));
  run(server, view, 20);

  expectNear(view.transform()->getLocalRotation(), { 0, 0, 30 }, 1e-3f);
  EXPECT_NEAR(view.position().x, 62.0f, 0.01f);
}

TEST(ConstantMotionSegments, AWriterCostsNoSegmentAWriteHoweverManyTicksItSkips)
{
  // Writes before the motion step, as an editor's arrive, and after it, as a script's do.
  for (const bool early : { false, true })
  {
    for (const int every : { 1, 2, 3, 8 })
    {
      MotionServer server;
      View view(server);
      run(server, view, 10);

      int segmentMessages = 0;
      for (int i = 0; i < 24; ++i)
      {
        const std::function<void()> write = [&] {
          if (i % every == 0)
          {
            transformOf(server.mover)->setPosition({ 0, static_cast<float>(i), 0 });
          }
        };
        const auto sent = early ? server.frame([] {}, write) : server.frame(write);
        segmentMessages += sent.segments ? 1 : 0;
        view.show(sent);
      }

      // Only the one that ends the segment views had.
      EXPECT_EQ(segmentMessages, 1) << early << " " << every;
      expectNear(view.position(), server.position(), 0.01f);

      run(server, view, 30);
      EXPECT_EQ(view.motion.queuedCount(), 1u) << early << " " << every;
      expectNear(view.position(), server.position(), 0.01f);
    }
  }
}

TEST(ConstantMotionSegments, ASnapshotsSegmentsAreNotDrawnBeforeItsTick)
{
  MotionServer server;
  View view(server);
  run(server, view, 10);

  View late(server);
  late.draw(4.0);

  EXPECT_NEAR(late.position().x, 10.0f, 0.01f);
}

TEST(ConstantMotionSegments, AViewForgetsTheSegmentsOfADeletedObject)
{
  MotionServer server;
  View view(server);
  run(server, view, 10);
  ASSERT_EQ(view.motion.queuedCount(), 1u);

  view.scene.objectManager->removeObject(view.scene.objectManager->getObjectByUUID(view.moverId));
  view.scene.objectManager->deleteObjectsMarkedForDeletion();
  view.motion.prune(view.targets());

  EXPECT_EQ(view.motion.queuedCount(), 0u);
}

TEST(ConstantMotionSegments, AReparentDropsTheOldSpaceAndTheServerSendsTheNewOne)
{
  MotionServer server;
  const auto carrier = fixtures::addObject(server.scene, "Carrier", { 100, 0, 0 });
  View view(server);
  run(server, view, 10);

  server.scene.objectManager->moveObject(server.mover, carrier, true);
  view.scene.objectManager->moveObject(view.scene.objectManager->getObjectByUUID(view.moverId),
                                       view.scene.objectManager->getObjectByUUID(carrier->getUUID()), true);
  view.motion.prune(view.targets());
  EXPECT_EQ(view.motion.queuedCount(), 0u);

  const auto sent = server.frame();
  EXPECT_TRUE(sent.segments.has_value());
  view.show(sent);
  expectNear(view.position(), server.position(), 0.01f);
}

TEST(ConstantMotionSegments, AViewThatDrawsNothingKeepsABoundedQueue)
{
  DeltaWire wire;
  const auto id = wire.assign(someUuid);
  const auto transform = std::make_shared<Transform>();
  const auto targetOf = [&transform](const uuids::uuid&) { return transform; };

  ViewMotion view;
  for (uint64_t tick = 1; tick <= 200; ++tick)
  {
    view.receive(buildMotionSegmentsMessage(0, { { id, { tick, {}, { { 0, 1, 0 } } } } }), wire.view, targetOf);
  }

  EXPECT_EQ(view.queuedCount(), ViewMotion::maxQueued);
}

TEST(ConstantMotionSegments, ABadMessageIsRefusedWholeAndAnUnknownIdSkipped)
{
  DeltaWire wire;
  const auto id = wire.assign(someUuid);
  const MotionSegment segment{ 5, {}, { { 0, 1, 0 } } };
  const auto whole = buildMotionSegmentsMessage(0, { { id, segment }, { id + 1, segment } });

  const auto transform = std::make_shared<Transform>();
  const auto targetOf = [&transform](const uuids::uuid&) { return transform; };
  ViewMotion view;
  view.receive(whole, wire.view, targetOf);
  EXPECT_EQ(view.queuedCount(), 1u);
  view.clear();

  for (std::size_t length = 0; length < whole.size(); ++length)
  {
    const net::Message truncated(net::MessageType::motionSegments, whole.bytes().first(length));
    EXPECT_THROW(view.receive(truncated, wire.view, targetOf), net::MessageError) << length;
  }

  auto bad = segment;
  bad.base.position.x = std::numeric_limits<float>::quiet_NaN();
  EXPECT_THROW(view.receive(buildMotionSegmentsMessage(0, { { id, segment }, { id, bad } }), wire.view, targetOf),
               net::MessageError);
  EXPECT_EQ(view.queuedCount(), 0u);
}
