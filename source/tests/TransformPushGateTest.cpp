#include <gtest/gtest.h>
#include <algorithm>

#include <TransformPushGate.h>

#include "TestScene.h"
#include "WireTypes.h"
#include "objects/Object.h"
#include "objects/components/Transform.h"

#include <Protocol.h>
#include <cstdint>
#include <glm/vec3.hpp>
#include <nlohmann/json.hpp>

namespace {
  using fixtures::transformOf;
}

TEST(TransformPushGate, TheFirstCallPushes)
{
  TransformPushGate gate;

  EXPECT_TRUE(gate.needsPush(7));
}

TEST(TransformPushGate, ZeroIsAnOrdinaryFirstID)
{
  TransformPushGate gate;

  EXPECT_TRUE(gate.needsPush(0));
  EXPECT_FALSE(gate.needsPush(0));
}

TEST(TransformPushGate, TheSameIDIsSkippedAfterThePush)
{
  TransformPushGate gate;

  EXPECT_TRUE(gate.needsPush(7));

  for (int i = 0; i < 100; ++i)
  {
    EXPECT_FALSE(gate.needsPush(7));
  }
}

TEST(TransformPushGate, AChangedIDPushesOnceThenSkips)
{
  TransformPushGate gate;

  EXPECT_TRUE(gate.needsPush(7));
  EXPECT_TRUE(gate.needsPush(8));
  EXPECT_FALSE(gate.needsPush(8));
  EXPECT_FALSE(gate.needsPush(8));
}

TEST(TransformPushGate, ReturningToAnEarlierIDPushesAgain)
{
  TransformPushGate gate;

  EXPECT_TRUE(gate.needsPush(9));
  EXPECT_TRUE(gate.needsPush(4));
  EXPECT_FALSE(gate.needsPush(4));
  EXPECT_TRUE(gate.needsPush(9));
  EXPECT_FALSE(gate.needsPush(9));
}

TEST(TransformPushGate, AFreshGateAfterReplacementPushesTheSameIDAgain)
{
  TransformPushGate gate;

  EXPECT_TRUE(gate.needsPush(7));
  EXPECT_FALSE(gate.needsPush(7));

  gate = TransformPushGate{};

  EXPECT_TRUE(gate.needsPush(7));
}

TEST(TransformPushGate, EveryTransformChangeMovesTheWorldUpdateID)
{
  fixtures::Scene scene;
  const auto parent = fixtures::addObject(scene, "Parent");
  const auto otherParent = fixtures::addObject(scene, "OtherParent");
  const auto child = fixtures::addChildObject(scene, "Child", parent);
  const auto transform = transformOf(child);

  auto last = transform->getWorldUpdateID();
  const auto expectChanged = [&]()
  {
    const auto current = transform->getWorldUpdateID();
    EXPECT_NE(current, last);
    last = current;
  };

  transform->setPosition(glm::vec3(1, 2, 3));
  expectChanged();

  transform->setScale(glm::vec3(2, 2, 2));
  expectChanged();

  transform->setRotation(glm::vec3(10, 20, 30));
  expectChanged();

  transformOf(parent)->setPosition(glm::vec3(5, 0, 0));
  expectChanged();

  child->setParent(otherParent);
  expectChanged();

  transform->markReparented();
  expectChanged();

  EXPECT_EQ(transform->getWorldUpdateID(), last);
}

TEST(TransformPushGate, WritingTheCurrentValueLeavesTheWorldUpdateIDAlone)
{
  fixtures::Scene scene;
  const auto transform = transformOf(fixtures::addObject(scene, "Object"));

  transform->setPosition(glm::vec3(1, 2, 3));
  transform->setRotation(glm::vec3(10, 20, 30));
  transform->setScale(glm::vec3(2, 2, 2));

  const auto before = transform->getWorldUpdateID();

  transform->setPosition(glm::vec3(1, 2, 3));
  transform->setRotation(glm::vec3(10, 20, 30));
  transform->setScale(glm::vec3(2, 2, 2));
  transform->move(glm::vec3(0));
  transform->loadFromJSON(transform->serialize());

  net::Message message(net::MessageType::editComponent);
  transform->pack(message);
  net::MessageReader reader(message);
  static_cast<void>(reader.read<ComponentType>());
  transform->unpack(reader);

  EXPECT_EQ(transform->getWorldUpdateID(), before);

  transform->move(glm::vec3(1, 0, 0));
  EXPECT_NE(transform->getWorldUpdateID(), before);
}

TEST(TransformPushGate, LoadingOrUnpackingADifferentValueMovesTheWorldUpdateID)
{
  fixtures::Scene scene;
  const auto transform = transformOf(fixtures::addObject(scene, "Object"));

  auto last = transform->getWorldUpdateID();

  auto data = transform->serialize();
  data["scale"] = { 3, 3, 3 };
  transform->loadFromJSON(data);
  EXPECT_NE(transform->getWorldUpdateID(), last);
  last = transform->getWorldUpdateID();

  net::Message message(net::MessageType::editComponent);
  message.write(glm::vec3(0));
  message.write(glm::vec3(0, 90, 0));
  message.write(glm::vec3(3, 3, 3));
  net::MessageReader reader(message);
  transform->unpack(reader);

  EXPECT_NE(transform->getWorldUpdateID(), last);
}

TEST(TransformPushGate, TheWorldUpdateIDFollowsEveryAncestorUntilItIsDestroyed)
{
  fixtures::Scene scene;
  auto grandparent = std::make_shared<Object>("Grandparent");
  const auto parent = std::make_shared<Object>("Parent");
  const auto child = std::make_shared<Object>("Child");
  parent->setParent(grandparent);
  child->setParent(parent);

  const auto transform = transformOf(child);
  const auto before = transform->getWorldUpdateID();

  transformOf(grandparent)->setPosition(glm::vec3(1, 0, 0));
  EXPECT_GT(transform->getWorldUpdateID(), before);
  EXPECT_EQ(transform->getWorldUpdateID(), transformOf(grandparent)->getLocalUpdateID());

  grandparent.reset();
  EXPECT_EQ(transform->getWorldUpdateID(),
            std::max(transform->getLocalUpdateID(), transformOf(parent)->getLocalUpdateID()));
}
