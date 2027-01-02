#include "TransformInterpolator.h"
#include "DeltaWire.h"
#include "Replication.h"
#include "TestScene.h"
#include "TransformWire.h"
#include "WireTypes.h"
#include "objects/Object.h"
#include "objects/ObjectManager.h"
#include "objects/components/RotationConvention.h"
#include "objects/components/Transform.h"
#include "scenes/SceneManager.h"
#include <Protocol.h>
#include <glm/geometric.hpp>
#include <gtest/gtest.h>
#include <nlohmann/json.hpp>
#include <algorithm>
#include <cmath>
#include <functional>
#include <memory>
#include <vector>

namespace {
  using fixtures::addObject;
  using fixtures::makeScene;
  using fixtures::Scene;
  using fixtures::transformOf;

  constexpr float tickSeconds = 1.0f / 60.0f;

  // A server and a view of one object each, sharing a fake local clock.
  struct Rig {
    Scene server = makeScene();
    Scene view = makeScene();
    std::shared_ptr<Object> source;
    std::shared_ptr<Object> shown;
    std::shared_ptr<Transform> transform;
    double time = 100.0;
    TransformInterpolator interpolator{[this] { return time; }};
    DeltaWire wire;

    Rig()
    {
      source = addObject(server, "Mover");

      net::Message snapshot(net::MessageType::snapshot);
      server.objectManager->pack(snapshot);
      net::MessageReader reader(snapshot);
      view.objectManager->unpack(reader);

      shown = view.objectManager->getAllObjects().front();
      transform = transformOf(shown);
      status(SceneStatus::running);
    }

    [[nodiscard]] double now() const
    {
      return time;
    }

    void advance(const double seconds)
    {
      time += seconds;
    }

    void status(const SceneStatus value)
    {
      interpolator.beforeApply(replication::buildSceneStatus(value));
    }

    net::Message deltaAt(const uint64_t tick, const glm::vec3& position, const glm::vec3& rotation = glm::vec3(0))
    {
      transformOf(source)->setPosition(position);
      transformOf(source)->setRotation(rotation);

      return wire.pack(*server.objectManager, { tick, tickSeconds });
    }

    void send(const uint64_t tick, const glm::vec3& position, const glm::vec3& rotation = glm::vec3(0))
    {
      interpolator.receive(*view.objectManager, deltaAt(tick, position, rotation), wire.view);
    }

    // A delta of one entry that carries only what entry sets.
    void sendParts(const uint64_t tick, transformWire::Entry entry)
    {
      entry.id = wire.assign(source->getUUID());

      net::Message message(net::MessageType::stateDelta);
      message.write(tick);
      message.write(tickSeconds);
      message.write<uint32_t>(1);
      transformWire::Cell cell(0);
      transformWire::packEntry(message, entry, cell);

      interpolator.receive(*view.objectManager, message, wire.view);
    }

    void advanceAndUpdate(const double seconds)
    {
      advance(seconds);
      interpolator.update();
    }

    [[nodiscard]] float x() const
    {
      return transform->getLocalPosition().x;
    }
  };

  transformWire::Entry positionOnly(const float x)
  {
    transformWire::Entry entry;
    entry.position = glm::vec3(x, 0.0f, 0.0f);

    return entry;
  }

  // Quarter turns about y are exact on the wire.
  transformWire::Entry turnedAndScaled()
  {
    transformWire::Entry entry;
    entry.rotation = glm::vec3(0.0f, 90.0f, 0.0f);
    entry.scale = glm::vec3(2.0f);

    return entry;
  }

  struct Motion {
    std::vector<float> steps;

    [[nodiscard]] float smallest() const { return *std::ranges::min_element(steps); }
    [[nodiscard]] float largest() const { return *std::ranges::max_element(steps); }
  };

  // An object moving one unit a tick, drawn at frameRate. arrival gives each tick's delivery time in seconds after
  // it was sent, or a negative number for a dropped one. Steps are recorded after half a second of warm-up.
  Motion drive(const double frameRate, const std::function<double(uint64_t)>& arrival)
  {
    Rig rig;
    const double frame = 1.0 / frameRate;
    Motion motion;
    uint64_t next = 1;
    float previous = 0.0f;

    for (double elapsed = 0.0; elapsed < 2.0; elapsed += frame)
    {
      for (; next * static_cast<double>(tickSeconds) + std::max(arrival(next), 0.0) <= elapsed; ++next)
      {
        if (arrival(next) >= 0.0)
        {
          rig.send(next, { static_cast<float>(next), 0.0f, 0.0f });
        }
      }

      rig.interpolator.update();
      if (elapsed > 0.5)
      {
        motion.steps.push_back(rig.x() - previous);
      }
      previous = rig.x();
      rig.advance(frame);
    }

    return motion;
  }
}

TEST(TransformInterpolator, ConstantMotionIsDrawnInEvenStepsAtAnyFrameRate)
{
  for (const double frameRate : { 60.0, 144.0, 240.0 })
  {
    const auto motion = drive(frameRate, [](uint64_t) { return 0.005; });
    const auto step = static_cast<float>(60.0 / frameRate);

    EXPECT_GT(motion.smallest(), step * 0.8f) << frameRate;
    EXPECT_LT(motion.largest(), step * 1.2f) << frameRate;
  }
}

TEST(TransformInterpolator, ADroppedDeltaInTenKeepsTheStepsSmall)
{
  const auto motion = drive(144.0, [](const uint64_t tick) { return tick % 10 == 0 ? -1.0 : 0.005; });

  EXPECT_GE(motion.smallest(), 0.0f);
  EXPECT_LT(motion.largest(), 0.6f);
}

TEST(TransformInterpolator, JitteredArrivalStaysMonotonicAndSmooth)
{
  const auto motion = drive(144.0, [](const uint64_t tick) { return 0.005 + static_cast<double>(tick * 7 % 5) * 0.005; });

  EXPECT_GE(motion.smallest(), 0.0f);
  EXPECT_LT(motion.largest(), 0.8f);
}

TEST(TransformInterpolator, ALateDeltaHoldsTheLastValueWithoutExtrapolating)
{
  Rig rig;
  rig.send(1, { 1.0f, 0.0f, 0.0f });
  for (int frame = 0; frame < 30; ++frame)
  {
    rig.advance(0.01);
    rig.interpolator.update();
  }

  EXPECT_EQ(rig.x(), 1.0f);
}

TEST(TransformInterpolator, ItDrawsInThePastAndEndsOnTheExactReceivedValues)
{
  Rig rig;
  const glm::vec3 position{ 0.1f, 0.2f, 0.3f };
  const glm::vec3 rotation{ 10.0f, 135.0f, -20.0f };
  rig.send(10, position, rotation);
  rig.interpolator.update();

  EXPECT_EQ(rig.x(), 0.0f);

  rig.advance(1.0);
  rig.interpolator.update();

  EXPECT_EQ(rig.transform->getLocalPosition(), position);
  EXPECT_EQ(rig.transform->getLocalRotation(), rotation);
  EXPECT_EQ(rig.transform->getLocalScale(), glm::vec3(1.0f));
  EXPECT_EQ(rig.interpolator.trackedCount(), 0u);
}

TEST(TransformInterpolator, AnObjectIdsMessageMidBlendLeavesThePositionAlone)
{
  Rig rig;
  rig.send(10, { 1.0f, 0.0f, 0.0f });
  // Half a tick before the new sample, in render time.
  rig.interpolator.update();
  rig.advance(TransformInterpolator::defaultDelay - tickSeconds / 2.0);
  rig.interpolator.update();

  const float blended = rig.x();
  ASSERT_GT(blended, 0.0f);
  ASSERT_LT(blended, 1.0f);

  rig.interpolator.beforeApply(rig.wire.ids.buildTable().value());

  EXPECT_EQ(rig.x(), blended);

  // Any other message writes the newest value.
  rig.interpolator.beforeApply(replication::buildSceneStatus(SceneStatus::running));

  EXPECT_EQ(rig.x(), 1.0f);
}

TEST(TransformInterpolator, RotationBlendsTheShortWay)
{
  Rig rig;
  rig.send(10, { 0.0f, 0.0f, 0.0f }, { 0.0f, 0.0f, 170.0f });
  rig.advance(1.0);
  rig.interpolator.update();

  rig.send(70, { 0.0f, 0.0f, 0.0f }, { 0.0f, 0.0f, -170.0f });
  // Half a tick before the new sample, in render time.
  rig.advance(TransformInterpolator::defaultDelay - tickSeconds / 2.0);
  rig.interpolator.update();

  const glm::vec3 forward = eulerDegreesToQuat(rig.transform->getLocalRotation()) * glm::vec3(1.0f, 0.0f, 0.0f);
  EXPECT_NEAR(forward.x, -1.0f, 0.001f);
}

TEST(TransformInterpolator, ATeleportIsNeverDrawnPartWay)
{
  Rig rig;
  for (uint64_t tick = 1; tick <= 20; ++tick)
  {
    rig.send(tick, { static_cast<float>(tick) * 0.1f, 0.0f, 0.0f });
    rig.advance(tickSeconds);
    rig.interpolator.update();
  }

  rig.send(21, { 100.0f, 0.0f, 0.0f });
  bool arrived = false;
  for (int frame = 0; frame < 60; ++frame)
  {
    rig.advance(0.005);
    rig.interpolator.update();

    EXPECT_TRUE(rig.x() <= 2.0f || rig.x() == 100.0f) << rig.x();
    arrived = arrived || rig.x() == 100.0f;
  }

  EXPECT_TRUE(arrived);
}

TEST(TransformInterpolator, AfterARestItHoldsUntilOneTickBeforeTheNewSample)
{
  Rig rig;
  rig.send(1, { 1.0f, 0.0f, 0.0f });
  rig.advance(2.0);
  rig.interpolator.update();
  ASSERT_EQ(rig.interpolator.trackedCount(), 0u);

  rig.send(121, { 2.0f, 0.0f, 0.0f });
  rig.advance(TransformInterpolator::defaultDelay - 2.0 * tickSeconds);
  rig.interpolator.update();
  EXPECT_EQ(rig.x(), 1.0f);

  rig.advance(1.5 * tickSeconds);
  rig.interpolator.update();
  EXPECT_GT(rig.x(), 1.2f);
  EXPECT_LT(rig.x(), 1.8f);
}

TEST(TransformInterpolator, SamplesUpToTheBlendGapApartBlendStraightAcross)
{
  Rig rig;
  rig.send(3, { 3.0f, 0.0f, 0.0f });
  rig.advance(9.0 * tickSeconds);
  rig.interpolator.update();
  rig.send(12, { 12.0f, 0.0f, 0.0f });

  // Six ticks before the new sample in render time, which a rest would still be holding.
  rig.advance(TransformInterpolator::defaultDelay - 6.0 * tickSeconds);
  rig.interpolator.update();

  EXPECT_GT(rig.x(), 4.0f);
  EXPECT_LT(rig.x(), 9.0f);
}

TEST(TransformInterpolator, DeltasApplyAtOnceWhileStoppedOrWithNoDelay)
{
  Rig rig;
  rig.status(SceneStatus::stopped);
  rig.send(1, { 1.0f, 0.0f, 0.0f });
  EXPECT_EQ(rig.x(), 1.0f);

  rig.status(SceneStatus::running);
  rig.interpolator.setDelay(0.0);
  rig.send(2, { 2.0f, 0.0f, 0.0f });
  EXPECT_EQ(rig.x(), 2.0f);
  EXPECT_EQ(rig.interpolator.trackedCount(), 0u);

  rig.interpolator.setDelay(0.06);
  rig.send(3, { 3.0f, 0.0f, 0.0f });
  EXPECT_EQ(rig.x(), 2.0f);
}

TEST(TransformInterpolator, AStatusChangeAndASnapshotLandOnTheNewestValuesAndDropTheSamples)
{
  for (const auto& message : { replication::buildSceneStatus(SceneStatus::paused),
                               net::Message(net::MessageType::snapshot) })
  {
    Rig rig;
    rig.send(1, { 1.0f, 0.0f, 0.0f });
    ASSERT_EQ(rig.interpolator.trackedCount(), 1u);

    rig.interpolator.beforeApply(message);

    EXPECT_EQ(rig.x(), 1.0f);
    EXPECT_EQ(rig.interpolator.trackedCount(), 0u);
  }
}

TEST(TransformInterpolator, OtherMessagesSeeTheNewestValuesAndTheBlendingGoesOn)
{
  Rig rig;
  rig.send(1, { 1.0f, 0.0f, 0.0f });
  rig.interpolator.update();
  ASSERT_EQ(rig.x(), 0.0f);

  rig.interpolator.beforeApply(net::Message(net::MessageType::objectSpawned));
  EXPECT_EQ(rig.x(), 1.0f);

  rig.interpolator.update();
  EXPECT_EQ(rig.x(), 0.0f);
  EXPECT_EQ(rig.interpolator.trackedCount(), 1u);
}

TEST(TransformInterpolator, ATransformEditWinsAtOnce)
{
  Rig rig;
  rig.send(1, { 1.0f, 0.0f, 0.0f });

  // The edit holds the value the server already sent, so only the message itself says it is an edit.
  const auto edit = replication::buildComponentEdit(rig.shown->getUUID(), transformOf(rig.source));
  rig.interpolator.beforeApply(edit);
  replication::applyComponentEdit(*rig.view.objectManager, edit);
  rig.interpolator.update();

  EXPECT_EQ(rig.x(), 1.0f);
  EXPECT_EQ(rig.interpolator.trackedCount(), 0u);
}

TEST(TransformInterpolator, AWriteByAnyoneElseStands)
{
  Rig rig;
  rig.send(1, { 1.0f, 0.0f, 0.0f });
  rig.interpolator.update();

  rig.transform->setPosition({ 50.0f, 0.0f, 0.0f });
  rig.advance(0.01);
  rig.interpolator.update();
  rig.interpolator.settle();

  EXPECT_EQ(rig.x(), 50.0f);
  EXPECT_EQ(rig.interpolator.trackedCount(), 0u);
}

// The order a script's reparent arrives in: the edit, the new local transform, then the tick's delta.
TEST(TransformInterpolator, AReparentNeverBlendsLocalTransformsOfTwoParents)
{
  Rig rig;
  const auto parent = addObject(rig.view, "Parent", { 100.0f, 0.0f, 0.0f });

  rig.send(1, { 101.0f, 0.0f, 0.0f });
  rig.advance(0.01);
  rig.interpolator.update();

  const auto uuid = rig.shown->getUUID();
  const auto parentUUID = parent->getUUID();
  net::Message reparent(net::MessageType::sceneEdit);
  reparent.writeString(replication::buildReparentObject(uuid, &parentUUID).dump());
  rig.interpolator.beforeApply(reparent);
  ASSERT_EQ(replication::applySceneEdit(*rig.view.objectManager, replication::buildReparentObject(uuid, &parentUUID)),
            replication::SceneEditResult::applied);

  // Computed from the newest value, not the delayed one.
  EXPECT_NEAR(rig.x(), 1.0f, 0.001f);

  transformOf(rig.source)->setPosition({ 2.0f, 0.0f, 0.0f });
  const auto edit = replication::buildComponentEdit(uuid, transformOf(rig.source));
  rig.interpolator.beforeApply(edit);
  replication::applyComponentEdit(*rig.view.objectManager, edit);
  rig.send(2, { 3.0f, 0.0f, 0.0f });

  for (int frame = 0; frame < 20; ++frame)
  {
    rig.advance(0.01);
    rig.interpolator.update();
    EXPECT_GE(rig.x(), 2.0f);
    EXPECT_LE(rig.x(), 3.0f);
  }
}

TEST(TransformInterpolator, ADestroyedObjectIsDropped)
{
  Rig rig;
  rig.send(1, { 1.0f, 0.0f, 0.0f });
  rig.view.objectManager->removeObject(rig.shown);
  rig.view.objectManager->deleteObjectsMarkedForDeletion();
  rig.shown.reset();
  rig.transform.reset();
  rig.interpolator.update();

  EXPECT_EQ(rig.interpolator.trackedCount(), 0u);
}

namespace {
  constexpr double frameSeconds = 1.0 / 144.0;

  // An object moving one unit per server step, drawn at 144 Hz. The server's tick counts only the steps it ran, so
  // any time it loses leaves its clock behind the view's.
  struct Stream {
    Rig rig;
    uint64_t tick = 0;
    double nextStep = rig.now();
    double stepSeconds = tickSeconds;

    // Frames on which the object held still.
    int run(const double seconds)
    {
      int held = 0;
      for (const double end = rig.now() + seconds; rig.now() < end; rig.advance(frameSeconds))
      {
        for (; nextStep <= rig.now(); nextStep += stepSeconds)
        {
          ++tick;
          rig.send(tick, { static_cast<float>(tick), 0.0f, 0.0f });
        }

        const float before = rig.x();
        rig.interpolator.update();
        held += rig.x() == before ? 1 : 0;
      }

      return held;
    }

    // The server is silent for this long, then carries on from the tick it had.
    void hitch(const double seconds)
    {
      nextStep += seconds;
      run(seconds);
    }
  };

  // Frames held over the two seconds after a hitch, once the delay has had time to fill again.
  int heldAfterHitch(const double seconds)
  {
    Stream stream;
    stream.run(1.0);
    stream.hitch(seconds);
    stream.run(0.15);

    return stream.run(2.0);
  }
}

TEST(TransformInterpolator, MotionIsSmoothAgainSoonAfterA200MsServerHitch)
{
  EXPECT_LE(heldAfterHitch(0.2), 5);
}

TEST(TransformInterpolator, MotionIsSmoothAgainSoonAfterA400MsServerHitch)
{
  EXPECT_LE(heldAfterHitch(0.4), 5);
}

TEST(TransformInterpolator, AServerSlowerThanRealTimeIsStillDrawnSmoothly)
{
  Stream stream;
  stream.stepSeconds = tickSeconds / 0.83;
  stream.run(0.5);

  EXPECT_LE(stream.run(10.0), 30);
}

TEST(TransformInterpolator, AHitchWhileStoppedDoesNotHoldUpTheFirstSecondsOfPlay)
{
  Stream stream;
  stream.run(1.0);
  stream.rig.status(SceneStatus::stopped);
  stream.rig.advance(0.4);
  stream.nextStep = stream.rig.now();
  stream.rig.status(SceneStatus::running);
  stream.run(0.15);

  EXPECT_LE(stream.run(2.0), 5);
}

// Spawning many objects in one frame must not rewrite every moving object for each of them.
TEST(TransformInterpolator, MessagesAfterTheFirstInAFrameWriteNothing)
{
  Rig rig;
  rig.send(1, { 1.0f, 0.0f, 0.0f });
  rig.interpolator.update();
  const std::size_t drawn = rig.interpolator.writeCount();

  for (int message = 0; message < 100; ++message)
  {
    rig.interpolator.beforeApply(net::Message(net::MessageType::objectSpawned));
  }

  EXPECT_EQ(rig.interpolator.writeCount(), drawn + 1);
  EXPECT_EQ(rig.x(), 1.0f);
}

TEST(TransformInterpolator, APartLeftOutKeepsTheNewestReceivedValueWhileBlending)
{
  Rig rig;
  rig.send(10, { 1.0f, 0.0f, 0.0f });
  rig.interpolator.update();
  rig.sendParts(13, turnedAndScaled());

  // Part way from the first sample to the second.
  rig.advanceAndUpdate(TransformInterpolator::defaultDelay + 1.5 * tickSeconds);
  ASSERT_GT(rig.transform->getLocalScale().x, 1.0f);
  ASSERT_LT(rig.transform->getLocalScale().x, 2.0f);

  rig.sendParts(14, positionOnly(2.0f));
  rig.advanceAndUpdate(1.0);

  EXPECT_EQ(rig.x(), 2.0f);
  EXPECT_EQ(rig.transform->getLocalRotation(), glm::vec3(0.0f, 90.0f, 0.0f));
  EXPECT_EQ(rig.transform->getLocalScale(), glm::vec3(2.0f));
}

TEST(TransformInterpolator, ASecondDeltaForATickKeepsWhatOnlyTheFirstCarried)
{
  for (const double delay : { TransformInterpolator::defaultDelay, 0.0 })
  {
    Rig rig;
    rig.interpolator.setDelay(delay);
    rig.sendParts(10, turnedAndScaled());
    rig.sendParts(10, positionOnly(2.0f));
    rig.advanceAndUpdate(1.0);

    EXPECT_EQ(rig.x(), 2.0f) << delay;
    EXPECT_EQ(rig.transform->getLocalRotation(), glm::vec3(0.0f, 90.0f, 0.0f)) << delay;
    EXPECT_EQ(rig.transform->getLocalScale(), glm::vec3(2.0f)) << delay;
  }
}

TEST(TransformInterpolator, ShownTickIsAbsentWhileStoppedPausedOrBeforeADelta)
{
  Rig rig;
  rig.interpolator.update();
  EXPECT_FALSE(rig.interpolator.shownTick().has_value());

  for (const auto status : { SceneStatus::paused, SceneStatus::stopped })
  {
    rig.status(SceneStatus::running);
    rig.send(10, { 1.0f, 0.0f, 0.0f });
    rig.interpolator.update();
    EXPECT_TRUE(rig.interpolator.shownTick().has_value());

    rig.status(status);
    rig.send(11, { 2.0f, 0.0f, 0.0f });
    rig.interpolator.update();
    EXPECT_FALSE(rig.interpolator.shownTick().has_value());
  }
}

TEST(TransformInterpolator, ShownTickTrailsTheServerByTheDelayAndIsCappedPastTheNewestDelta)
{
  Rig rig;
  rig.send(60, { 1.0f, 0.0f, 0.0f });
  rig.interpolator.update();

  const auto delayed = rig.interpolator.shownTick();
  ASSERT_TRUE(delayed.has_value());
  EXPECT_EQ(delayed->tickSeconds, tickSeconds);
  EXPECT_NEAR(delayed->tick, 60.0 - TransformInterpolator::defaultDelay / tickSeconds, 1e-3);

  rig.advanceAndUpdate(1.0);
  const auto capped = rig.interpolator.shownTick();
  ASSERT_TRUE(capped.has_value());
  EXPECT_NEAR(capped->tick, 60.0 + TransformInterpolator::maxMotionLead / tickSeconds, 1e-3);
}

TEST(TransformInterpolator, ShownTickIsTheNewestTickWithNoDelay)
{
  Rig rig;
  rig.interpolator.setDelay(0.0);
  rig.send(42, { 1.0f, 0.0f, 0.0f });
  rig.advanceAndUpdate(1.0);

  const auto shown = rig.interpolator.shownTick();
  ASSERT_TRUE(shown.has_value());
  EXPECT_NEAR(shown->tick, 42.0, 1e-3);
}
