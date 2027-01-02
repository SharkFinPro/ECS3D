#include <gtest/gtest.h>

#include "ComponentRegistration.h"
#include "ComponentRegistry.h"
#include "Replication.h"
#include "TestScene.h"
#include "WireTypes.h"
#include "objects/Object.h"
#include "objects/ObjectManager.h"
#include "objects/components/Animator.h"
#include <AddComponentOffer.h>

#include <Protocol.h>
#include <nlohmann/json.hpp>
#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <memory>
#include <string>
#include <utility>
#include <vector>
#include <uuid.h>

namespace {
  constexpr float notANumber = std::numeric_limits<float>::quiet_NaN();
  constexpr float infinity = std::numeric_limits<float>::infinity();

  const uuids::uuid walk = uuids::uuid::from_string("01234567-89ab-4def-8123-456789abcdef").value();
  const uuids::uuid run = uuids::uuid::from_string("123e4567-e89b-12d3-a456-426614174000").value();

  // Every authored field away from its default, with a state mid fade.
  std::shared_ptr<Animator> customized()
  {
    auto animator = std::make_shared<Animator>();
    animator->setClip(walk);
    animator->setPlayOnStart(false);
    animator->setSpeed(-2.5f);
    animator->setLoop(false);
    animator->play(run, 0.5f, 0.25f, 42);

    return animator;
  }

  void expectSameFields(const Animator& actual, const Animator& expected)
  {
    EXPECT_EQ(actual.getClip(), expected.getClip());
    EXPECT_EQ(actual.getPlayOnStart(), expected.getPlayOnStart());
    EXPECT_EQ(actual.getSpeed(), expected.getSpeed());
    EXPECT_EQ(actual.getLoop(), expected.getLoop());
    EXPECT_EQ(*actual.getLayers(), *expected.getLayers());
  }

  // The fields in pack order after the discriminator.
  net::Message payload(const float speed, const AnimationState& state)
  {
    net::Message message(net::MessageType::undefined);
    message.write(walk);
    message.write(false);
    message.write(speed);
    message.write(false);
    message.write(std::uint8_t{ 1 });
    packAnimationState(message, state);

    return message;
  }

  // A payload with `count` layers claimed and one further layer written.
  net::Message layeredPayload(const std::uint8_t count, const float weight, const std::string& maskBone = "spine")
  {
    net::Message message(net::MessageType::undefined);
    message.write(walk);
    message.write(false);
    message.write(2.0f);
    message.write(false);
    message.write(count);
    packAnimationState(message, AnimationState{ .clip = walk });
    message.writeString(maskBone);
    message.write(weight);
    message.write(true);
    packAnimationState(message, AnimationState{ .clip = run });

    return message;
  }

  void unpackInto(Animator& animator, const net::Message& message)
  {
    net::MessageReader reader(message);
    animator.unpack(reader);
  }

  net::Message packed(const Component& component)
  {
    net::Message message(net::MessageType::undefined);
    component.pack(message);

    return message;
  }

  // What a view does with a packed component.
  void receive(Animator& view, const Animator& source)
  {
    const auto message = packed(source);
    net::MessageReader reader(message);
    static_cast<void>(reader.read<ComponentType>());
    view.unpack(reader);
  }

  std::vector<std::uint8_t> bytesOf(const net::Message& message)
  {
    const auto bytes = message.bytes();

    return { bytes.begin(), bytes.end() };
  }

  void expectAcceptedByTheWire(const Animator& animator)
  {
    net::Message message(net::MessageType::undefined);
    packAnimationState(message, animator.getState());
    net::MessageReader reader(message);

    EXPECT_NO_THROW(static_cast<void>(unpackAnimationState(reader)));
  }

  std::shared_ptr<Animator> animatorOf(const std::shared_ptr<Object>& object)
  {
    return object->getComponent<Animator>(ComponentType::animator);
  }
}

TEST(Animator, ItStartsWithItsDefaultsAndTheRegistryAndTypeMapsKnowIt)
{
  ComponentRegistry registry;
  registerDataComponents(registry);

  const auto animator = std::dynamic_pointer_cast<Animator>(registry.create("Animator"));
  ASSERT_NE(animator, nullptr);
  EXPECT_TRUE(animator->getClip().is_nil());
  EXPECT_TRUE(animator->getPlayOnStart());
  EXPECT_EQ(animator->getSpeed(), 1.0f);
  EXPECT_TRUE(animator->getLoop());
  EXPECT_EQ(animator->getState(), AnimationState{});
  EXPECT_EQ(animator->getPackedType(), ComponentType::animator);
  EXPECT_EQ(componentTypeToString.at(ComponentType::animator), "Animator");
  EXPECT_EQ(componentTypeToRegistryKey.at(ComponentType::animator), "Animator");
}

TEST(Animator, ItsJsonRoundTripsTheAuthoredFieldsAndNeverTheState)
{
  const auto source = customized();
  const auto saved = source->serialize();

  EXPECT_EQ(saved.at("type"), "Animator");
  EXPECT_EQ(saved.at("clip"), uuids::to_string(walk));
  EXPECT_FALSE(saved.contains("state"));
  EXPECT_EQ(Animator().serialize().at("clip"), "");

  Animator loaded;
  loaded.loadFromJSON(saved);
  expectSameFields(loaded, *source);
  EXPECT_EQ(loaded.getState(), AnimationState{});

  for (const auto& stale : { nlohmann::json{ { "clip", uuids::to_string(run) } }, nlohmann::json("walking") })
  {
    auto data = saved;
    data["state"] = stale;

    Animator animator;
    EXPECT_NO_THROW(animator.loadFromJSON(data));
    EXPECT_EQ(animator.getState(), AnimationState{});
    expectSameFields(animator, *source);
  }
}

TEST(Animator, ItsJsonLoadRefusesMalformedFieldsClampsSpeedAndSkipsNonNumbers)
{
  const auto layer = [](const char* key, const nlohmann::json& value)
  {
    return nlohmann::json::array({ nlohmann::json{ { key, value } } });
  };
  const std::pair<const char*, nlohmann::json> bad[] = {
    { "clip", "not-a-uuid" }, { "clip", 7 }, { "playOnStart", "yes" }, { "loop", nullptr },
    { "layers", nlohmann::json::object() }, { "layers", nlohmann::json::array({ 1 }) },
    { "layers", nlohmann::json::array({ {}, {}, {}, {} }) }, { "layers", layer("maskBone", 1) },
    { "layers", layer("weight", "half") }, { "layers", layer("syncToBase", 1) }
  };

  for (const auto& [key, value] : bad)
  {
    auto data = customized()->serialize();
    data["layers"] = layer("maskBone", "spine");
    data[key] = value;

    Animator animator;
    EXPECT_THROW(animator.loadFromJSON(data), RefusedPayload) << key;
    expectSameFields(animator, Animator());
  }

  Animator animator;
  animator.loadFromJSON(nlohmann::json{ { "speed", 99.0 } });
  EXPECT_EQ(animator.getSpeed(), Animator::maxSpeed);
  animator.loadFromJSON(nlohmann::json{ { "speed", -99.0 } });
  EXPECT_EQ(animator.getSpeed(), Animator::minSpeed);

  for (const auto& notANumberValue : { nlohmann::json(nullptr), nlohmann::json("fast") })
  {
    nlohmann::json data = nlohmann::json::object();
    data["speed"] = notANumberValue;
    animator.loadFromJSON(data);
    EXPECT_EQ(animator.getSpeed(), Animator::minSpeed);
  }

  animator.setSpeed(notANumber);
  animator.setSpeed(infinity);
  EXPECT_EQ(animator.getSpeed(), Animator::minSpeed);
}

TEST(Animator, TheWireRoundTripsEveryFieldAndTheStateByteForByte)
{
  const auto source = customized();
  const auto message = packed(*source);

  net::MessageReader reader(message);
  EXPECT_EQ(reader.read<ComponentType>(), ComponentType::animator);

  Animator loaded;
  loaded.unpack(reader);
  expectSameFields(loaded, *source);
  EXPECT_EQ(loaded.getState(), source->getState());
  EXPECT_EQ(bytesOf(packed(loaded)), bytesOf(message));
}

TEST(Animator, TheWireRefusesBadPayloadsAndAssignsNothing)
{
  AnimationState badState;
  badState.blendSeconds = notANumber;

  AnimationState goodState;
  goodState.clip = run;
  goodState.sequence = 3;

  const auto full = payload(2.0f, goodState);
  net::Message cut(net::MessageType::undefined);
  for (std::size_t i = 0; i + 1 < full.bytes().size(); ++i)
  {
    cut.write(full.bytes()[i]);
  }

  const std::pair<const char*, net::Message> bad[] = {
    { "NaN speed", payload(notANumber, goodState) }, { "infinite speed", payload(infinity, goodState) },
    { "fast speed", payload(10.5f, goodState) }, { "slow speed", payload(-10.5f, goodState) },
    { "bad state", payload(2.0f, badState) }, { "cut short", cut }
  };

  for (const auto& [what, message] : bad)
  {
    Animator animator;
    EXPECT_ANY_THROW(unpackInto(animator, message)) << what;
    expectSameFields(animator, Animator());
    EXPECT_EQ(animator.getState(), AnimationState{}) << what;
  }

  Animator animator;
  unpackInto(animator, full);
  EXPECT_EQ(animator.getClip(), walk);
  EXPECT_EQ(animator.getSpeed(), 2.0f);
  EXPECT_EQ(animator.getState(), goodState);
}

TEST(Animator, ItsLayersRoundTripTheWireAndTheJson)
{
  for (const std::size_t further : { 0, 2 })
  {
    const auto source = customized();
    const AnimationLayers layers{ { .maskBone = "spine", .weight = 0.25f, .syncToBase = true }, { .weight = 0.0f } };
    source->setLayers(AnimationLayers(layers.begin(), layers.begin() + static_cast<std::ptrdiff_t>(further)));
    source->playOnLayer(2, walk, 0.5f, 0.75f, false, 50);

    Animator received;
    receive(received, *source);
    expectSameFields(received, *source);
    EXPECT_EQ(bytesOf(packed(received)), bytesOf(packed(*source))) << further;
    EXPECT_EQ(received.getLayerState(2), source->getLayerState(2));

    Animator loaded;
    loaded.loadFromJSON(source->serialize());
    expectSameFields(loaded, *source);
    loaded.loadFromJSON(nlohmann::json::object());
    expectSameFields(loaded, *source);
  }
}

TEST(Animator, OneLayerIsPackedAsAStateAlwaysWas)
{
  Animator animator;
  animator.setClip(walk);
  animator.play(run, 0.5f, 0.25f, 42);

  net::Message expected(net::MessageType::undefined);
  // The authored fields, then the count and the state.
  expected.write(ComponentType::animator).write(walk).write(true).write(1.0f).write(true);
  expected.write(std::uint8_t{ 1 }).write(run).write(std::uint64_t{ 42 }).write(0.25f).write(1.0f).write(true);
  expected.write(0.5f).write(std::uint16_t{ 1 });

  EXPECT_EQ(bytesOf(packed(animator)), bytesOf(expected));
}

TEST(Animator, TheWireRefusesBadLayersAndAssignsNothing)
{
  const std::pair<const char*, net::Message> bad[] = {
    { "no layers", layeredPayload(0, 0.5f) }, { "too many layers", layeredPayload(5, 0.5f) },
    { "low weight", layeredPayload(2, -0.1f) }, { "high weight", layeredPayload(2, 1.1f) },
    { "NaN weight", layeredPayload(2, notANumber) }, { "bone not UTF-8", layeredPayload(2, 0.5f, "\xff") }
  };

  for (const auto& [what, message] : bad)
  {
    Animator animator;
    EXPECT_THROW(unpackInto(animator, message), RefusedPayload) << what;
    expectSameFields(animator, Animator());
    EXPECT_EQ(animator.getState(), AnimationState{}) << what;
  }

  Animator animator;
  unpackInto(animator, layeredPayload(2, 0.5f));
  EXPECT_EQ(animator.getLayerState(1).clip, run);
}

TEST(Animator, ALayerPlaysStopsAndResumesApartFromTheBase)
{
  Animator animator;
  animator.setLayers({ {} });
  animator.resetForStart(1);
  const auto base = animator.getState();

  animator.playOnLayer(1, run, 0.5f, 0.25f, false, 10);
  const AnimationState played{ .clip = run, .startTick = 10, .startPhase = 0.25f, .loop = false, .blendSeconds = 0.5f,
                               .sequence = 1 };
  EXPECT_EQ(animator.getLayerState(1), played);
  EXPECT_EQ(animator.getState(), base);

  Animator view;
  receive(view, animator);
  EXPECT_EQ(view.takeArrivedStates(1), std::vector<AnimationState>{ played });

  animator.stopLayer(1, 0.75f, 12);
  EXPECT_EQ(animator.getLayerState(1),
            (AnimationState{ .startTick = 12, .loop = false, .blendSeconds = 0.75f, .sequence = 2 }));

  EXPECT_TRUE(animator.resume(20, 50));
  EXPECT_EQ(animator.getLayerState(1).startTick, 42u);
  EXPECT_EQ(animator.getState().startTick, 31u);

  // Neither a layer that does not exist nor a dropped one has anything playing.
  animator.playOnLayer(2, run, 0.0f, 0.0f, true, 60);
  EXPECT_EQ(animator.getLayerState(2), AnimationState{});
  animator.setLayers({});
  animator.setLayers({ {} });
  EXPECT_EQ(animator.getLayerState(1), AnimationState{});
}

TEST(Animator, ADuplicateKeepsThatALayerHasFinished)
{
  const auto scene = fixtures::makeScene();
  const auto object = fixtures::addObject(scene, "Hero");
  const auto source = std::make_shared<Animator>();
  object->addComponent(source);
  scene.objectManager->start();
  source->setLayers({ {} });
  source->resetForStart(1);
  source->playOnLayer(1, run, 0.0f, 0.0f, false, 1);
  ASSERT_TRUE(source->takeLayerFinished(1, 5, 0.25f, 1.0f));

  scene.objectManager->duplicateObject(object);
  const auto copy = animatorOf(scene.objectManager->getObjects().back());
  ASSERT_EQ(copy->getLayerState(1), source->getLayerState(1));
  EXPECT_FALSE(copy->takeLayerFinished(1, 6, 0.25f, 1.0f));
}

TEST(Animator, LayerWeightsAreClampedAndAnUnchangedOneKeepsTheList)
{
  Animator animator;
  animator.setLayers({ { .weight = 7.0f }, { .weight = notANumber }, {}, {} });
  ASSERT_EQ(*animator.getLayers(), AnimationLayers(maxAnimationLayers - 1));

  const auto held = animator.getLayers();
  animator.setLayerWeight(1, 2.0f);
  animator.setLayerWeight(1, notANumber);
  animator.setLayerWeight(4, 0.5f);
  EXPECT_EQ(animator.getLayers(), held);

  animator.setLayerWeight(2, -1.0f);
  EXPECT_EQ((*animator.getLayers())[1].weight, 0.0f);
}

TEST(Animator, PlayAndStopRaiseTheSequenceAndKeepSpeedAndLoop)
{
  Animator animator;
  animator.setSpeed(-2.0f);
  animator.setLoop(false);
  animator.resetForStart(1);

  animator.play(walk, 0.5f, 0.25f, 10);
  EXPECT_EQ(animator.getState(), (AnimationState{ .clip = walk, .startTick = 10, .startPhase = 0.25f, .speed = -2.0f,
                                                  .loop = false, .blendSeconds = 0.5f, .sequence = 1 }));

  animator.play(walk, 0.0f, 0.0f, 11);
  EXPECT_EQ(animator.getState().sequence, 2);

  animator.stop(0.75f, 12);
  EXPECT_EQ(animator.getState(), (AnimationState{ .startTick = 12, .speed = -2.0f, .loop = false,
                                                  .blendSeconds = 0.75f, .sequence = 3 }));

  // The authored fields are not the state's.
  EXPECT_TRUE(animator.getClip().is_nil());

  AnimationState last;
  last.sequence = 65535;
  unpackInto(animator, payload(1.0f, last));
  animator.play(run, 0.0f, 0.0f, 13);
  EXPECT_EQ(animator.getState().sequence, 0);
}

TEST(Animator, SetSpeedKeepsTheSequenceAndThePhase)
{
  constexpr float tickSeconds = 0.25f;
  constexpr float duration = 2.0f;

  struct Case {
    const char* what;
    float speed;
    bool loop;
    float startPhase;
    std::uint64_t ticks;
    float newSpeed;
  };

  const Case cases[] = {
    { "forward", 1.0f, true, 0.1f, 2, 3.0f }, { "backward", -1.0f, true, 0.9f, 2, 2.0f },
    { "looping across the end", 1.0f, true, 0.9f, 3, -4.0f }, { "not looping", 1.0f, false, 0.25f, 3, 0.5f },
    { "held at the end", 1.0f, false, 0.5f, 40, -1.0f }
  };

  for (const auto& c : cases)
  {
    Animator animator;
    animator.setSpeed(c.speed);
    animator.setLoop(c.loop);
    animator.resetForStart(0);
    animator.play(walk, 0.5f, c.startPhase, 100);
    animator.markStateSent();

    const std::uint64_t tick = 100 + c.ticks;
    const auto before = animator.getState();
    animator.setSpeed(c.newSpeed, tick, tickSeconds, duration);
    const auto after = animator.getState();

    EXPECT_NEAR(phaseAt(after, static_cast<double>(tick), tickSeconds, duration),
                phaseAt(before, static_cast<double>(tick), tickSeconds, duration), 1e-6f) << c.what;
    EXPECT_EQ(after.speed, c.newSpeed) << c.what;
    EXPECT_EQ(after.startTick, tick) << c.what;
    EXPECT_EQ(after.sequence, before.sequence) << c.what;
    EXPECT_EQ(after.blendSeconds, 0.0f) << c.what;
    EXPECT_EQ(animator.getSpeed(), c.speed) << c.what;
  }
}

TEST(Animator, SetSpeedClampsAndIgnoresNonFiniteInput)
{
  Animator animator;
  animator.setSpeed(99.0f, 5, 0.25f, 2.0f);
  EXPECT_EQ(animator.getState().speed, Animator::maxSpeed);

  const auto before = animator.getState();
  animator.setSpeed(notANumber, 9, 0.25f, 2.0f);
  animator.setSpeed(-infinity, 9, 0.25f, 2.0f);
  EXPECT_EQ(animator.getState(), before);
}

TEST(Animator, SetPhaseKeepsTheSequenceAndCarriesTheGlideTime)
{
  Animator animator;
  animator.play(walk, 0.5f, 0.0f, 10);
  animator.markStateSent();

  animator.setPhase(0.75f, 0.2f, 20);

  EXPECT_EQ(animator.getState(), (AnimationState{ .clip = walk, .startTick = 20, .startPhase = 0.75f,
                                                  .blendSeconds = 0.2f, .sequence = 1 }));
}

namespace blendChanges {
  void speed(Animator& animator) { animator.setSpeed(2.0f, 10, 0.25f, 1.0f); }
  void nextSpeed(Animator& animator) { animator.setSpeed(2.0f, 11, 0.25f, 1.0f); }
  void glide(Animator& animator) { animator.setPhase(0.5f, 0.2f, 10); }
  void shorterGlide(Animator& animator) { animator.setPhase(0.5f, 0.1f, 10); }
  void jump(Animator& animator) { animator.setPhase(0.5f, 0.0f, 10); }
  void loop(Animator& animator) { animator.setLoop(false, 11, 0.25f, 1.0f); }
  void play(Animator& animator) { animator.play(run, 0.5f, 0.0f, 10); }
  void stop(Animator& animator) { animator.stop(0.5f, 10); }
  void pack(Animator& animator) { static_cast<void>(packed(animator)); }
  void send(Animator& animator) { animator.markStateSent(); }
  void resume(Animator& animator) { static_cast<void>(animator.resume(10, 10)); }

  void receive(Animator& animator)
  {
    unpackInto(animator, payload(1.0f, AnimationState{ .startTick = 10, .blendSeconds = 0.4f }));
  }

  struct Case {
    const char* what;
    std::vector<void (*)(Animator&)> changes;
    float blend;
  };

  void expectBlends(const std::vector<Case>& cases)
  {
    for (const auto& c : cases)
    {
      Animator animator;
      animator.resetForStart(1);

      for (const auto& change : c.changes)
      {
        change(animator);
      }

      EXPECT_EQ(animator.getState().blendSeconds, c.blend) << c.what;
    }
  }
}

TEST(Animator, AFadeOrGlideTimeNotSentYetSurvivesLaterChanges)
{
  using namespace blendChanges;

  expectBlends({
    { "speed", { speed }, 0.0f },
    { "glide, speed", { glide, speed }, 0.2f },
    { "speed, glide", { speed, glide }, 0.2f },
    { "glide, speed, speed", { glide, speed, speed }, 0.2f },
    { "glide, shorter glide, speed", { glide, shorterGlide, speed }, 0.1f },
    { "glide, jump, speed", { glide, jump, speed }, 0.0f },
    { "play, speed", { play, speed }, 0.5f },
    { "stop, speed", { stop, speed }, 0.5f },
    { "play, glide, speed", { play, glide, speed }, 0.5f },
    { "play, speed, glide", { play, speed, glide }, 0.5f },
    { "glide, play, speed", { glide, play, speed }, 0.5f },
    { "glide, next tick's speed", { glide, nextSpeed }, 0.2f },
    { "play, next tick's speed", { play, nextSpeed }, 0.5f },
    { "glide, loop", { glide, loop }, 0.2f },
    { "play, loop", { play, loop }, 0.5f },
    { "glide, packed, speed", { glide, pack, speed }, 0.2f }
  });
}

TEST(Animator, AFadeOrGlideTimeOfAStateThatCountsAsSentIsReplaced)
{
  using namespace blendChanges;

  expectBlends({
    { "play, sent, loop", { play, send, loop }, 0.0f },
    { "glide, sent, speed", { glide, send, speed }, 0.0f },
    { "play, sent, speed", { play, send, speed }, 0.0f },
    { "play, sent, glide, speed", { play, send, glide, speed }, 0.2f },
    { "glide, received, speed", { glide, receive, speed }, 0.0f },
    { "play, received, speed", { play, receive, speed }, 0.0f },
    { "glide, resumed, speed", { glide, resume, speed }, 0.0f },
    { "play, resumed, speed", { play, resume, speed }, 0.0f }
  });
}

TEST(Animator, ADuplicateHasNoTimeLeftToSend)
{
  for (const bool glides : { true, false })
  {
    const auto scene = fixtures::makeScene();
    const auto object = fixtures::addObject(scene, "Hero");
    const auto source = std::make_shared<Animator>();
    object->addComponent(source);
    scene.objectManager->start();
    source->resetForStart(1);
    glides ? source->setPhase(0.5f, 0.2f, 10) : source->play(run, 0.2f, 0.0f, 10);

    scene.objectManager->duplicateObject(object);
    const auto copy = animatorOf(scene.objectManager->getObjects().back());
    ASSERT_NE(copy, source);
    ASSERT_EQ(copy->getState(), source->getState());

    // A later setPhase replaces a glide anyway, so only setSpeed shows one that was kept.
    glides ? copy->setSpeed(2.0f, 50, 0.25f, 1.0f) : copy->setPhase(0.8f, 0.0f, 50);

    EXPECT_EQ(copy->getState().blendSeconds, 0.0f) << glides;
  }
}

TEST(Animator, AStateReceivedOnThisTickDoesNotCountAsRaised)
{
  AnimationState received;
  received.startTick = 10;
  received.blendSeconds = 0.5f;

  Animator animator;
  animator.play(walk, 0.5f, 0.0f, 10);
  unpackInto(animator, payload(1.0f, received));
  animator.setSpeed(2.0f, 10, 0.25f, 1.0f);

  EXPECT_EQ(animator.getState().blendSeconds, 0.0f);
}

TEST(Animator, ACopyKeepsTheFadeOfAClipRaisedThisTick)
{
  Animator source;
  source.play(walk, 0.5f, 0.0f, 10);

  Animator copy;
  unpackInto(copy, payload(1.0f, source.getState()));
  copy.continueFrom(source);
  copy.setSpeed(2.0f, 10, 0.25f, 1.0f);

  EXPECT_EQ(copy.getState().blendSeconds, 0.5f);
  EXPECT_EQ(copy.getState().speed, 2.0f);
}

TEST(Animator, SetLoopOnTheStateKeepsTheSequenceAndThePhase)
{
  Animator animator;
  animator.play(walk, 0.5f, 0.0f, 0);
  animator.markStateSent();

  // Two ticks of a quarter second are half of the clip.
  animator.setLoop(false, 2, 0.25f, 1.0f);

  auto state = animator.getState();
  EXPECT_FALSE(state.loop);
  EXPECT_EQ(state.sequence, 1);
  EXPECT_EQ(state.startTick, 2u);
  EXPECT_FLOAT_EQ(state.startPhase, 0.5f);
  EXPECT_EQ(state.blendSeconds, 0.0f);
  // The authored field is another thing.
  EXPECT_TRUE(animator.getLoop());

  animator.play(run, 0.5f, 0.0f, 10);
  animator.setLoop(true, 10, 0.25f, 1.0f);

  state = animator.getState();
  EXPECT_TRUE(state.loop);
  EXPECT_EQ(state.blendSeconds, 0.5f);
}

TEST(Animator, TurningLoopingOffOnALapBoundaryBeginsALapTheWayTheClipPlays)
{
  constexpr float duration = 1.0f;

  for (const std::uint64_t rate : { 50, 60 })
  {
    const float tickSeconds = 1.0f / static_cast<float>(rate);

    for (const float speed : { 1.0f, -1.0f })
    {
      for (std::uint64_t laps = 1; laps <= 5; ++laps)
      {
        SCOPED_TRACE(testing::Message() << rate << " ticks, speed " << speed << ", lap " << laps);

        const float begin = speed > 0.0f ? 0.0f : 1.0f;
        const std::uint64_t tick = laps * rate;

        Animator animator;
        animator.setSpeed(speed, 0, tickSeconds, duration);
        animator.play(walk, 0.0f, begin, 0);
        animator.setLoop(false, tick, tickSeconds, duration);

        EXPECT_EQ(animator.getState().startPhase, begin);
        EXPECT_FALSE(animator.takeFinished(tick, tickSeconds, duration));
        EXPECT_FALSE(animator.takeFinished(tick + rate - 1, tickSeconds, duration));
        EXPECT_TRUE(animator.takeFinished(tick + rate, tickSeconds, duration));
      }
    }
  }
}

TEST(Animator, TurningLoopingOffBetweenBoundariesOrAtSpeedZeroKeepsTheLoopedPhase)
{
  Animator animator;
  animator.play(walk, 0.0f, 0.0f, 0);
  animator.setLoop(false, 125, 0.02f, 1.0f);
  EXPECT_NEAR(animator.getState().startPhase, 0.5f, 1e-6f);

  Animator still;
  still.setSpeed(0.0f, 0, 0.02f, 1.0f);
  still.play(walk, 0.0f, 1.0f, 0);
  still.setLoop(false, 0, 0.02f, 1.0f);
  EXPECT_EQ(still.getState().startPhase, 0.0f);
}

TEST(Animator, AFinishedClipResumedByLoopingRaisesNoSecondEvent)
{
  constexpr float tickSeconds = 0.25f;

  Animator animator;
  animator.play(walk, 0.0f, 0.0f, 0);
  animator.setLoop(false, 0, tickSeconds, 1.0f);
  EXPECT_TRUE(animator.takeFinished(4, tickSeconds, 1.0f));

  animator.setLoop(true, 5, tickSeconds, 1.0f);
  EXPECT_NEAR(phaseAt(animator.getState(), 7.0, tickSeconds, 1.0f), 0.5f, 1e-6f);

  animator.setLoop(false, 7, tickSeconds, 1.0f);
  EXPECT_TRUE(finishedAt(animator.getState(), 9.0, tickSeconds, 1.0f));
  EXPECT_FALSE(animator.takeFinished(9, tickSeconds, 1.0f));

  animator.play(walk, 0.0f, 0.0f, 10);
  EXPECT_TRUE(animator.takeFinished(14, tickSeconds, 1.0f));
}

TEST(Animator, ResetForStartBuildsAFreshStateFromTheAuthoredFields)
{
  for (const bool playOnStart : { true, false })
  {
    for (const float speed : { 2.0f, -2.0f })
    {
      Animator animator;
      animator.setClip(walk);
      animator.setPlayOnStart(playOnStart);
      animator.setSpeed(speed);
      animator.setLoop(false);
      animator.play(run, 0.5f, 0.5f, 3);

      animator.resetForStart(7);

      EXPECT_EQ(animator.getState(), (AnimationState{ .clip = playOnStart ? walk : uuids::uuid{}, .startTick = 7,
                                                      .startPhase = speed < 0.0f ? 1.0f : 0.0f, .speed = speed,
                                                      .loop = false }));

      // No sequence is raised any more, so a change in the same tick writes its own time.
      animator.setPhase(0.5f, 0.25f, 7);
      EXPECT_EQ(animator.getState().blendSeconds, 0.25f);
    }
  }
}

TEST(Animator, BadInputStillLeavesAStateTheWireAccepts)
{
  Animator animator;

  animator.play(walk, notANumber, notANumber, 1);
  EXPECT_EQ(animator.getState().clip, walk);
  EXPECT_EQ(animator.getState().startPhase, 0.0f);
  EXPECT_EQ(animator.getState().blendSeconds, 0.0f);
  expectAcceptedByTheWire(animator);

  animator.play(run, -1.0f, 7.0f, 2);
  EXPECT_EQ(animator.getState().startPhase, 1.0f);
  EXPECT_EQ(animator.getState().blendSeconds, 0.0f);
  expectAcceptedByTheWire(animator);

  animator.stop(infinity, 3);
  EXPECT_EQ(animator.getState().blendSeconds, 0.0f);
  expectAcceptedByTheWire(animator);

  const auto before = animator.getState();
  animator.setPhase(notANumber, 1.0f, 4);
  EXPECT_EQ(animator.getState(), before);

  animator.setPhase(-3.0f, -infinity, 5);
  EXPECT_EQ(animator.getState().startPhase, 0.0f);
  EXPECT_EQ(animator.getState().blendSeconds, 0.0f);
  expectAcceptedByTheWire(animator);

  animator.play(walk, 0.0f, 0.5f, 6);
  animator.setSpeed(1.0f, 8, notANumber, 1.0f);
  expectAcceptedByTheWire(animator);
}

TEST(Animator, AnEditAndASnapshotCarryARunningStateAndStopRestoresTheAuthoredFields)
{
  const auto source = fixtures::makeScene();
  const auto sourceObject = fixtures::addObject(source, "Hero");
  const auto sent = std::make_shared<Animator>();
  sourceObject->addComponent(sent);
  source.objectManager->start();
  sent->play(walk, 0.5f, 0.25f, 42);

  for (const bool asEdit : { true, false })
  {
    const auto target = fixtures::makeScene();
    const auto targetObject = fixtures::addObject(target, "Hero");
    const auto received = std::make_shared<Animator>();
    targetObject->addComponent(received);
    const auto authored = received->serialize();
    target.objectManager->start();

    if (asEdit)
    {
      const auto edit = replication::buildComponentEdit(targetObject->getUUID(), sent);
      ASSERT_EQ(replication::applyComponentEdit(*target.objectManager, edit),
                replication::ComponentEditResult::applied);
      EXPECT_EQ(animatorOf(targetObject)->getState(), sent->getState());

      target.objectManager->stop();
      EXPECT_EQ(animatorOf(targetObject)->getState(), AnimationState{});
      EXPECT_EQ(animatorOf(targetObject)->serialize(), authored);
    }
    else
    {
      net::Message message(net::MessageType::undefined);
      sourceObject->pack(message);
      net::MessageReader reader(message);
      targetObject->unpack(reader);

      EXPECT_EQ(animatorOf(targetObject)->getState(), sent->getState());
    }
  }
}

TEST(Animator, StartIfNeededStartsOnceAndNotAfterAReset)
{
  Animator animator;
  animator.setClip(walk);

  EXPECT_TRUE(animator.startIfNeeded(4));
  EXPECT_EQ(animator.getState().startTick, 4u);
  EXPECT_FALSE(animator.startIfNeeded(9));
  EXPECT_EQ(animator.getState().startTick, 4u);

  Animator reset;
  reset.resetForStart(2);
  EXPECT_FALSE(reset.startIfNeeded(9));
}

TEST(Animator, TakeFinishedIsTrueOncePerSequence)
{
  Animator animator;
  animator.setLoop(false);
  animator.setClip(walk);
  animator.resetForStart(0);

  EXPECT_FALSE(animator.takeFinished(3, 0.25f, 1.0f));
  EXPECT_TRUE(animator.takeFinished(4, 0.25f, 1.0f));
  EXPECT_FALSE(animator.takeFinished(5, 0.25f, 1.0f));

  // Neither starts another sequence.
  animator.setSpeed(2.0f, 6, 0.25f, 1.0f);
  animator.setPhase(1.0f, 0.0f, 6);
  EXPECT_FALSE(animator.takeFinished(7, 0.25f, 1.0f));

  animator.play(walk, 0.0f, 1.0f, 8);
  EXPECT_TRUE(animator.takeFinished(8, 0.25f, 1.0f));

  animator.stop(0.0f, 9);
  EXPECT_FALSE(animator.takeFinished(20, 0.25f, 1.0f));

  animator.resetForStart(30);
  EXPECT_TRUE(animator.takeFinished(34, 0.25f, 1.0f));
}

TEST(Animator, ResumeMovesTheStartByThePauseAndKeepsTheRest)
{
  Animator unstarted;
  EXPECT_FALSE(unstarted.resume(1, 5));
  EXPECT_EQ(unstarted.getState(), AnimationState{});

  Animator animator;
  animator.resetForStart(10);
  animator.play(walk, 0.5f, 0.25f, 12);
  auto expected = animator.getState();

  EXPECT_TRUE(animator.resume(20, 50));
  expected.startTick = 42;
  EXPECT_EQ(animator.getState(), expected);

  // A state that began during the pause begins now.
  animator.play(run, 0.5f, 0.0f, 70);
  EXPECT_TRUE(animator.resume(60, 90));
  EXPECT_EQ(animator.getState().startTick, 90u);

  // The resume counts as sent, so a change writes its own time.
  animator.setPhase(0.5f, 0.125f, 90);
  EXPECT_EQ(animator.getState().blendSeconds, 0.125f);
}

TEST(Animator, ItIsOfferedUntilTheObjectHasOne)
{
  const auto scene = fixtures::makeScene();
  const auto object = fixtures::addObject(scene, "Hero");
  const auto entry = std::ranges::find(addComponentOffer::entries, ComponentType::animator,
                                       &addComponentOffer::Entry::checkType);
  ASSERT_NE(entry, addComponentOffer::entries.end());
  EXPECT_TRUE(addComponentOffer::isOffered(*object, *entry));

  object->addComponent(scene.componentRegistry->create(entry->key));

  EXPECT_FALSE(addComponentOffer::isOffered(*object, *entry));
}

TEST(Animator, TheStatesThatArrivedAreTakenOnceInOrderAndEqualOnesAreNotRecorded)
{
  Animator animator;
  AnimationState first;
  first.clip = walk;
  AnimationState second;
  second.clip = run;

  unpackInto(animator, payload(1.0f, AnimationState{}));
  EXPECT_TRUE(animator.takeArrivedStates().empty());

  unpackInto(animator, payload(1.0f, first));
  unpackInto(animator, payload(2.0f, first));
  unpackInto(animator, payload(1.0f, second));

  EXPECT_EQ(animator.takeArrivedStates(), (std::vector<AnimationState>{ first, second }));
  EXPECT_TRUE(animator.takeArrivedStates().empty());
}

TEST(Animator, ChangesMadeHereAreNotRecordedAsArrived)
{
  Animator animator;
  animator.play(walk, 0.0f, 0.0f, 1);
  animator.resetForStart(2);
  EXPECT_TRUE(animator.takeArrivedStates().empty());

  AnimationState state;
  state.clip = run;
  unpackInto(animator, payload(1.0f, state));
  EXPECT_EQ(animator.takeArrivedStates(), std::vector<AnimationState>{ state });
}

TEST(Animator, PastTheCapTheOldestArrivedStateIsDropped)
{
  Animator animator;
  AnimationState state;

  for (std::uint64_t tick = 1; tick <= Animator::maxArrivedStates + 2; ++tick)
  {
    state.startTick = tick;
    unpackInto(animator, payload(1.0f, state));
  }

  const auto arrived = animator.takeArrivedStates();
  ASSERT_EQ(arrived.size(), Animator::maxArrivedStates);
  EXPECT_EQ(arrived.front().startTick, 3u);
  EXPECT_EQ(arrived.back().startTick, Animator::maxArrivedStates + 2);
}

TEST(Animator, ArrivedStatesChangeNothingThatIsPacked)
{
  const auto source = customized();

  Animator copy;
  net::Message message = packed(*source);
  net::MessageReader reader(message);
  static_cast<void>(reader.read<ComponentType>());
  copy.unpack(reader);

  const auto waiting = packed(copy);
  EXPECT_EQ(copy.takeArrivedStates().size(), 1u);
  const auto taken = packed(copy);

  net::MessageReader first(waiting);
  net::MessageReader second(taken);
  ASSERT_EQ(first.remaining(), second.remaining());
  while (first.remaining() > 0)
  {
    EXPECT_EQ(first.read<uint8_t>(), second.read<uint8_t>());
  }
}
