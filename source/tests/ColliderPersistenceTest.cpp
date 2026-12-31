#include <gtest/gtest.h>

#include "objects/components/collisions/BoxCollider.h"
#include "objects/components/collisions/CapsuleCollider.h"
#include "objects/components/collisions/Collider.h"
#include "objects/components/collisions/ConvexMeshCollider.h"
#include "objects/components/collisions/CylinderCollider.h"
#include "objects/components/collisions/SphereCollider.h"
#include "objects/components/collisions/Terrain.h"
#include "WireTypes.h"

#include <Protocol.h>
#include <glm/vec3.hpp>
#include <nlohmann/json.hpp>
#include <cstdint>
#include <initializer_list>
#include <limits>
#include <memory>

namespace {
  template <typename T>
  std::shared_ptr<T> throughJson(const std::shared_ptr<T>& source)
  {
    auto loaded = std::make_shared<T>();
    loaded->loadFromJSON(source->serialize());

    return loaded;
  }

  template <typename T>
  void unpackInto(const std::shared_ptr<T>& source, const std::shared_ptr<T>& target)
  {
    // The framing is what matters here, not the message type: pack writes the component alone.
    net::Message message(net::MessageType::undefined);
    source->pack(message);

    net::MessageReader reader(message);
    // pack writes the type discriminator first; unpack expects the reader positioned after it.
    static_cast<void>(reader.read<ComponentType>());

    target->unpack(reader);
  }

  template <typename T>
  std::shared_ptr<T> throughTheWire(const std::shared_ptr<T>& source)
  {
    auto loaded = std::make_shared<T>();
    unpackInto(source, loaded);

    return loaded;
  }

  constexpr uint32_t distinctiveMask = 0x5A5Au;

  std::shared_ptr<SphereCollider> sphereFromWireWithLayer(const uint32_t layer)
  {
    net::Message message(net::MessageType::undefined);
    message.write(ComponentType::SubComponentType_sphereCollider);
    message.write(false);
    message.write(glm::vec3(0));
    message.write(1.0f);
    message.write(true);
    message.write(layer);
    message.write(distinctiveMask);
    message.write(0.25f);
    message.write(uuids::uuid{});

    net::MessageReader reader(message);
    static_cast<void>(reader.read<ComponentType>());

    auto collider = std::make_shared<SphereCollider>();
    collider->unpack(reader);

    return collider;
  }

  std::shared_ptr<BoxCollider> boxFromWireWithLayer(const uint32_t layer)
  {
    net::Message message(net::MessageType::undefined);
    message.write(ComponentType::SubComponentType_boxCollider);
    message.write(false);
    message.write(glm::vec3(0));
    message.write(glm::vec3(1));
    message.write(glm::vec3(0));
    message.write(true);
    message.write(layer);
    message.write(distinctiveMask);
    message.write(0.25f);
    message.write(uuids::uuid{});

    net::MessageReader reader(message);
    static_cast<void>(reader.read<ComponentType>());

    auto collider = std::make_shared<BoxCollider>();
    collider->unpack(reader);

    return collider;
  }
}

TEST(ColliderPersistence, ABoxKeepsItsGizmoFlagThroughBothPaths)
{
  const auto collider = std::make_shared<BoxCollider>();
  collider->setRenderCollider(true);

  // The save file and the wire have to describe the same collider; the flag rode one and not the other.
  EXPECT_TRUE(throughJson(collider)->getRenderCollider());
  EXPECT_TRUE(throughTheWire(collider)->getRenderCollider());
}

TEST(ColliderPersistence, ASphereKeepsItsGizmoFlagThroughBothPaths)
{
  const auto collider = std::make_shared<SphereCollider>();
  collider->setRenderCollider(true);

  EXPECT_TRUE(throughJson(collider)->getRenderCollider());
  EXPECT_TRUE(throughTheWire(collider)->getRenderCollider());
}

TEST(ColliderPersistence, ABoxClearsItsGizmoFlagThroughBothPaths)
{
  const auto collider = std::make_shared<BoxCollider>();
  collider->setRenderCollider(false);

  // The targets start flagged so a load that skipped the field would leave true behind.
  const auto json = std::make_shared<BoxCollider>();
  json->setRenderCollider(true);
  json->loadFromJSON(collider->serialize());
  EXPECT_FALSE(json->getRenderCollider());

  const auto wire = std::make_shared<BoxCollider>();
  wire->setRenderCollider(true);
  unpackInto(collider, wire);
  EXPECT_FALSE(wire->getRenderCollider());
}

TEST(ColliderPersistence, ASphereClearsItsGizmoFlagThroughBothPaths)
{
  const auto collider = std::make_shared<SphereCollider>();
  collider->setRenderCollider(false);

  // The targets start flagged so a load that skipped the field would leave true behind.
  const auto json = std::make_shared<SphereCollider>();
  json->setRenderCollider(true);
  json->loadFromJSON(collider->serialize());
  EXPECT_FALSE(json->getRenderCollider());

  const auto wire = std::make_shared<SphereCollider>();
  wire->setRenderCollider(true);
  unpackInto(collider, wire);
  EXPECT_FALSE(wire->getRenderCollider());
}

TEST(ColliderPersistence, ABoxWithNoGizmoFlagKeyDefaultsToOff)
{
  const auto collider = std::make_shared<BoxCollider>();

  auto saved = collider->serialize();
  saved.erase("renderCollider");

  const auto loaded = std::make_shared<BoxCollider>();
  loaded->setRenderCollider(true);
  loaded->loadFromJSON(saved);

  EXPECT_FALSE(loaded->getRenderCollider());
}

TEST(ColliderPersistence, ASphereWithNoGizmoFlagKeyDefaultsToOff)
{
  const auto collider = std::make_shared<SphereCollider>();

  auto saved = collider->serialize();
  saved.erase("renderCollider");

  const auto loaded = std::make_shared<SphereCollider>();
  loaded->setRenderCollider(true);
  loaded->loadFromJSON(saved);

  EXPECT_FALSE(loaded->getRenderCollider());
}

TEST(ColliderPersistence, ABoxRoundTripsItsLayerAndMask)
{
  const auto collider = std::make_shared<BoxCollider>();
  collider->setLayer(7);
  collider->setMask(0xF0u);
  collider->setIsTrigger(true);

  const auto fromJson = throughJson(collider);
  EXPECT_EQ(fromJson->getLayer(), 7u);
  EXPECT_EQ(fromJson->getMask(), 0xF0u);
  EXPECT_TRUE(fromJson->isTrigger());

  const auto fromWire = throughTheWire(collider);
  EXPECT_EQ(fromWire->getLayer(), 7u);
  EXPECT_EQ(fromWire->getMask(), 0xF0u);
  EXPECT_TRUE(fromWire->isTrigger());
}

TEST(ColliderPersistence, AnOutOfRangeLayerIsClampedOnLoad)
{
  const auto collider = std::make_shared<BoxCollider>();

  auto saved = collider->serialize();
  saved["layer"] = 99u;

  // The layer indexes a 32-bit mask, so a hand-edited or corrupt file must not shift out of range.
  const auto loaded = std::make_shared<BoxCollider>();
  loaded->loadFromJSON(saved);

  EXPECT_EQ(loaded->getLayer(), 31u);
}

TEST(ColliderPersistence, AnOutOfRangeLayerIsClampedOffTheWire)
{
  const auto past = sphereFromWireWithLayer(32);
  EXPECT_EQ(past->getLayer(), 31u);
  EXPECT_EQ(past->getMask(), distinctiveMask);
  EXPECT_TRUE(past->isTrigger());

  const auto last = sphereFromWireWithLayer(31);
  EXPECT_EQ(last->getLayer(), 31u);
  EXPECT_EQ(last->getMask(), distinctiveMask);

  EXPECT_EQ(sphereFromWireWithLayer(30)->getLayer(), 30u);
}

TEST(ColliderPersistence, ASphereRoundTripsItsLayerMaskAndTrigger)
{
  const auto collider = std::make_shared<SphereCollider>();
  collider->setLayer(7);
  collider->setMask(0xF0u);
  collider->setIsTrigger(true);

  for (const auto& loaded : { throughJson(collider), throughTheWire(collider) })
  {
    EXPECT_EQ(loaded->getLayer(), 7u);
    EXPECT_EQ(loaded->getMask(), 0xF0u);
    EXPECT_TRUE(loaded->isTrigger());
  }
}

TEST(ColliderPersistence, ABoxWithNoTriggerLayerOrMaskKeysLoadsTheDefaults)
{
  auto saved = std::make_shared<BoxCollider>()->serialize();
  saved.erase("isTrigger");
  saved.erase("layer");
  saved.erase("mask");

  const auto loaded = std::make_shared<BoxCollider>();
  loaded->setIsTrigger(true);
  loaded->setLayer(9);
  loaded->setMask(0x3u);
  loaded->loadFromJSON(saved);

  EXPECT_FALSE(loaded->isTrigger());
  EXPECT_EQ(loaded->getLayer(), 0u);
  EXPECT_EQ(loaded->getMask(), 0xFFFFFFFFu);
}

TEST(ColliderPersistence, ASphereWithNoTriggerLayerOrMaskKeysLoadsTheDefaults)
{
  auto saved = std::make_shared<SphereCollider>()->serialize();
  saved.erase("isTrigger");
  saved.erase("layer");
  saved.erase("mask");

  const auto loaded = std::make_shared<SphereCollider>();
  loaded->setIsTrigger(true);
  loaded->setLayer(9);
  loaded->setMask(0x3u);
  loaded->loadFromJSON(saved);

  EXPECT_FALSE(loaded->isTrigger());
  EXPECT_EQ(loaded->getLayer(), 0u);
  EXPECT_EQ(loaded->getMask(), 0xFFFFFFFFu);
}

TEST(ColliderPersistence, TheLayerSetterClampsAtTheLastLayer)
{
  const auto box = std::make_shared<BoxCollider>();
  const auto sphere = std::make_shared<SphereCollider>();

  for (const auto& collider : std::initializer_list<std::shared_ptr<Collider>>{ box, sphere })
  {
    collider->setLayer(31);
    EXPECT_EQ(collider->getLayer(), 31u);

    collider->setLayer(32);
    EXPECT_EQ(collider->getLayer(), 31u);

    collider->setLayer(0xFFFFFFFFu);
    EXPECT_EQ(collider->getLayer(), 31u);

    collider->setLayer(30);
    EXPECT_EQ(collider->getLayer(), 30u);
  }
}

TEST(ColliderPersistence, ALayerAtTheBoundaryLoadsUnchangedAndOnePastItClamps)
{
  auto boxSaved = std::make_shared<BoxCollider>()->serialize();
  auto sphereSaved = std::make_shared<SphereCollider>()->serialize();

  for (auto* saved : { &boxSaved, &sphereSaved })
  {
    (*saved)["layer"] = 31u;
  }

  const auto box = std::make_shared<BoxCollider>();
  const auto sphere = std::make_shared<SphereCollider>();
  box->loadFromJSON(boxSaved);
  sphere->loadFromJSON(sphereSaved);
  EXPECT_EQ(box->getLayer(), 31u);
  EXPECT_EQ(sphere->getLayer(), 31u);

  boxSaved["layer"] = 32u;
  sphereSaved["layer"] = 32u;
  box->setLayer(2);
  sphere->setLayer(2);
  box->loadFromJSON(boxSaved);
  sphere->loadFromJSON(sphereSaved);
  EXPECT_EQ(box->getLayer(), 31u);
  EXPECT_EQ(sphere->getLayer(), 31u);
}

TEST(ColliderPersistence, AnOutOfRangeBoxLayerIsClampedOffTheWire)
{
  const auto past = boxFromWireWithLayer(32);
  EXPECT_EQ(past->getLayer(), 31u);
  EXPECT_EQ(past->getMask(), distinctiveMask);
  EXPECT_TRUE(past->isTrigger());

  const auto last = boxFromWireWithLayer(31);
  EXPECT_EQ(last->getLayer(), 31u);
  EXPECT_EQ(last->getMask(), distinctiveMask);

  EXPECT_EQ(boxFromWireWithLayer(30)->getLayer(), 30u);
}

TEST(ColliderPersistence, AConvexMeshKeepsItsGizmoFlagThroughBothPaths)
{
  const auto collider = std::make_shared<ConvexMeshCollider>();
  collider->setRenderCollider(true);

  EXPECT_TRUE(throughJson(collider)->getRenderCollider());
  EXPECT_TRUE(throughTheWire(collider)->getRenderCollider());

  collider->setRenderCollider(false);

  EXPECT_FALSE(throughJson(collider)->getRenderCollider());
  EXPECT_FALSE(throughTheWire(collider)->getRenderCollider());
}

TEST(ColliderPersistence, AConvexMeshRoundTripsItsLayerAndMask)
{
  const auto collider = std::make_shared<ConvexMeshCollider>();
  collider->setLayer(7);
  collider->setMask(0xF0u);
  collider->setIsTrigger(true);

  for (const auto& loaded : { throughJson(collider), throughTheWire(collider) })
  {
    EXPECT_EQ(loaded->getLayer(), 7u);
    EXPECT_EQ(loaded->getMask(), 0xF0u);
    EXPECT_TRUE(loaded->isTrigger());
  }
}

TEST(ColliderPersistence, AnOutOfRangeConvexMeshLayerIsClampedOnLoad)
{
  auto saved = std::make_shared<ConvexMeshCollider>()->serialize();
  saved["layer"] = 99u;

  const auto loaded = std::make_shared<ConvexMeshCollider>();
  loaded->loadFromJSON(saved);

  EXPECT_EQ(loaded->getLayer(), 31u);
}

template <typename T>
class ColliderBounciness : public ::testing::Test {};

using BouncyShapes = ::testing::Types<BoxCollider, SphereCollider, CapsuleCollider, CylinderCollider,
                                      ConvexMeshCollider>;
TYPED_TEST_SUITE(ColliderBounciness, BouncyShapes);

TYPED_TEST(ColliderBounciness, RoundTripsThroughJsonAndTheWire)
{
  const auto collider = std::make_shared<TypeParam>();
  collider->setBounciness(0.35f);

  EXPECT_FLOAT_EQ(throughJson(collider)->getBounciness(), 0.35f);
  EXPECT_FLOAT_EQ(throughTheWire(collider)->getBounciness(), 0.35f);
}

TYPED_TEST(ColliderBounciness, LoadsZeroWithoutAKeyAndClampsAStoredValue)
{
  auto saved = std::make_shared<TypeParam>()->serialize();
  const auto loaded = std::make_shared<TypeParam>();

  loaded->setBounciness(0.5f);
  saved.erase("bounciness");
  loaded->loadFromJSON(saved);
  EXPECT_EQ(loaded->getBounciness(), 0.0f);

  saved["bounciness"] = 5.0f;
  loaded->loadFromJSON(saved);
  EXPECT_EQ(loaded->getBounciness(), 1.0f);

  // What a non-finite float saves as keeps the current value.
  saved["bounciness"] = nullptr;
  loaded->loadFromJSON(saved);
  EXPECT_EQ(loaded->getBounciness(), 1.0f);
}

TYPED_TEST(ColliderBounciness, IsClampedByTheSetterWhichIgnoresNonFiniteValues)
{
  const auto collider = std::make_shared<TypeParam>();

  collider->setBounciness(2.0f);
  EXPECT_EQ(collider->getBounciness(), 1.0f);
  collider->setBounciness(-1.0f);
  EXPECT_EQ(collider->getBounciness(), 0.0f);

  collider->setBounciness(0.25f);
  collider->setBounciness(std::numeric_limits<float>::quiet_NaN());
  collider->setBounciness(std::numeric_limits<float>::infinity());
  EXPECT_EQ(collider->getBounciness(), 0.25f);
}

TYPED_TEST(ColliderBounciness, ANonFiniteValueOffTheWireIsRefusedWithNothingAssigned)
{
  const auto source = std::make_shared<TypeParam>();
  source->setLayer(7);
  net::Message packed(net::MessageType::undefined);
  source->pack(packed);

  // Bounciness is packed just before the material: replace it with an infinity.
  net::Message hostile(net::MessageType::undefined);
  hostile.appendBytes(packed.bytes().first(packed.bytes().size() - sizeof(uuids::uuid) - sizeof(float)));
  hostile.write(std::numeric_limits<float>::infinity());
  hostile.write(uuids::uuid{});

  const auto target = std::make_shared<TypeParam>();
  net::MessageReader reader(hostile);
  static_cast<void>(reader.read<ComponentType>());
  EXPECT_ANY_THROW(target->unpack(reader));
  EXPECT_EQ(target->getLayer(), 0u);
}

TEST(ColliderPersistence, ATerrainHasNoBounciness)
{
  const auto terrain = std::make_shared<Terrain>();
  terrain->setBounciness(0.5f);

  EXPECT_EQ(terrain->getBounciness(), 0.0f);
  EXPECT_FALSE(terrain->serialize().contains("bounciness"));
}
