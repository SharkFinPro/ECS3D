#include <gtest/gtest.h>

#include "TestScene.h"
#include "WireTypes.h"
#include "bindings/BindingContext.h"
#include "bindings/RigidBodyBindings.h"
#include "objects/Object.h"
#include "objects/components/RigidBody.h"

#include <Protocol.h>
#include <glm/vec3.hpp>
#include <nlohmann/json.hpp>
#include <uuid.h>
#include <cstdint>

namespace {
  constexpr std::uint8_t tipping = axisLock::x | axisLock::z;

  nlohmann::json withoutLocks(nlohmann::json data)
  {
    data.erase("lockedMovement");
    data.erase("lockedRotation");

    return data;
  }
}

TEST(RigidBodyAxisLock, JsonAndTheWireCarryTheLocksAheadOfTheVelocities)
{
  RigidBody source;
  source.setLockedMovement(axisLock::y);
  source.setLockedRotation(tipping);
  source.setVelocity({ 1, 0, 3 });
  EXPECT_EQ(source.serialize().at("lockedMovement"), nlohmann::json({ false, true, false }));

  // The targets hold other locks, which must not filter the incoming velocity.
  RigidBody loaded;
  loaded.setLockedMovement(axisLock::x);
  loaded.loadFromJSON(source.serialize());

  net::Message message(net::MessageType::undefined);
  source.pack(message);
  net::MessageReader reader(message);
  static_cast<void>(reader.read<ComponentType>());
  RigidBody unpacked;
  unpacked.setLockedMovement(axisLock::x);
  unpacked.unpack(reader);
  EXPECT_EQ(reader.remaining(), 0u);

  for (const RigidBody* target : { &loaded, &unpacked })
  {
    EXPECT_EQ(target->getLockedMovement(), axisLock::y);
    EXPECT_EQ(target->getLockedRotation(), tipping);
    EXPECT_EQ(target->getVelocity(), glm::vec3(1, 0, 3));
  }
}

TEST(RigidBodyAxisLock, AbsentAndMalformedKeysKeepTheHeldLocks)
{
  RigidBody fresh;
  fresh.loadFromJSON(withoutLocks(fresh.serialize()));
  EXPECT_EQ(fresh.getLockedMovement(), 0);
  EXPECT_EQ(fresh.getLockedRotation(), 0);

  RigidBody held;
  held.setLockedMovement(axisLock::z);
  held.loadFromJSON(withoutLocks(held.serialize()));
  EXPECT_EQ(held.getLockedMovement(), axisLock::z);

  for (const auto& bad : { nlohmann::json(7), nlohmann::json({ true, true }), nlohmann::json({ true, 1, false }) })
  {
    auto data = held.serialize();
    data["lockedMovement"] = bad;
    held.loadFromJSON(data);
    EXPECT_EQ(held.getLockedMovement(), axisLock::z) << bad.dump();
  }
}

TEST(RigidBodyAxisLock, UnpackRefusesBitsOutsideTheThreeAxes)
{
  RigidBody source;
  net::Message packed(net::MessageType::undefined);
  source.pack(packed);
  net::MessageReader fields(packed);
  static_cast<void>(fields.read<ComponentType>());

  for (const bool rotation : { false, true })
  {
    net::Message message(net::MessageType::undefined);
    message.write(glm::vec3(0));
    message.write(0.5f);
    message.write(true);
    message.write(-9.81f);
    message.write(glm::vec3(0));
    message.write(10.0f);
    message.write(0.0f);
    message.write(0.5f);
    message.write(static_cast<std::uint8_t>(rotation ? 0 : 8));
    message.write(static_cast<std::uint8_t>(rotation ? 8 : 0));
    message.write(glm::vec3(0));
    message.write(false);
    net::MessageReader reader(message);

    RigidBody target;
    EXPECT_THROW(target.unpack(reader), RefusedPayload) << rotation;
  }
}

TEST(RigidBodyAxisLock, ScriptsReadAndWriteTheLocksAndOnlyAChangeIsReplicated)
{
  const auto scene = fixtures::makeScene();
  const auto object = fixtures::addObject(scene, "Scripted", { 0, 0, 0 });
  const auto body = fixtures::addRigidBody(object);
  const auto uuid = uuids::to_string(object->getUUID());

  BindingContext::setObjectManager(scene.objectManager.get());
  static_cast<void>(BindingContext::takeComponentEdits());
  const auto bindings = RigidBodyBindingsProvider::getBindings();

  bindings.setLockedMovement(uuid.c_str(), 0);
  bindings.setLockedRotation(uuid.c_str(), 8);
  EXPECT_TRUE(BindingContext::takeComponentEdits().empty());

  bindings.setLockedMovement(uuid.c_str(), axisLock::y);
  EXPECT_EQ(BindingContext::takeComponentEdits().size(), 1u);
  bindings.setLockedRotation(uuid.c_str(), tipping);
  EXPECT_EQ(BindingContext::takeComponentEdits().size(), 1u);

  EXPECT_EQ(body->getLockedMovement(), axisLock::y);
  EXPECT_EQ(bindings.getLockedMovement(uuid.c_str()), axisLock::y);
  EXPECT_EQ(bindings.getLockedRotation(uuid.c_str()), tipping);
  EXPECT_EQ(bindings.getLockedRotation("not-a-uuid"), 0);

  BindingContext::setObjectManager(nullptr);
}
