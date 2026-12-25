#include <gtest/gtest.h>

#include "ComponentRegistration.h"
#include "ComponentRegistry.h"
#include "TestScene.h"
#include "WireTypes.h"
#include "objects/Object.h"
#include "objects/ObjectManager.h"
#include "objects/components/AudioListener.h"

#include <Protocol.h>
#include <nlohmann/json.hpp>
#include <cstdint>
#include <memory>

TEST(AudioListener, ItStartsActive)
{
  const AudioListener listener;

  EXPECT_TRUE(listener.isActive());
  EXPECT_EQ(listener.getPackedType(), ComponentType::audioListener);
}

TEST(AudioListener, TheRegistryCreatesOneByItsKeyAndTheTypeMapsAgree)
{
  ComponentRegistry registry;
  registerDataComponents(registry);

  const auto component = registry.create("AudioListener");
  EXPECT_NE(std::dynamic_pointer_cast<AudioListener>(component), nullptr);
  EXPECT_EQ(componentTypeToRegistryKey.at(ComponentType::audioListener), "AudioListener");
  EXPECT_EQ(componentTypeToString.at(ComponentType::audioListener), "Audio Listener");

  // The packed value is the wire discriminator, so it sits after every earlier type.
  EXPECT_GT(static_cast<std::uint8_t>(ComponentType::audioListener),
            static_cast<std::uint8_t>(ComponentType::particleEmitter));

  // Positive control: another key does not make one.
  EXPECT_EQ(std::dynamic_pointer_cast<AudioListener>(registry.create("Camera")), nullptr);
}

TEST(AudioListener, ItsJsonAndWireRoundTripActive)
{
  AudioListener source;
  source.setActive(false);

  const auto saved = source.serialize();
  EXPECT_EQ(saved.at("type"), "AudioListener");

  AudioListener fromJson;
  fromJson.loadFromJSON(saved);
  EXPECT_FALSE(fromJson.isActive());

  fromJson.loadFromJSON(nlohmann::json::object());
  EXPECT_FALSE(fromJson.isActive());

  net::Message message(net::MessageType::undefined);
  source.pack(message);
  net::MessageReader reader(message);
  EXPECT_EQ(reader.read<ComponentType>(), ComponentType::audioListener);

  AudioListener fromWire;
  fromWire.unpack(reader);
  EXPECT_FALSE(fromWire.isActive());
}

TEST(AudioListener, AMalformedActiveIsRefusedAndChangesNothing)
{
  AudioListener listener;
  listener.setActive(false);

  for (const nlohmann::json& value : { nlohmann::json("yes"), nlohmann::json(1), nlohmann::json(nullptr) })
  {
    nlohmann::json data = nlohmann::json::object();
    data["active"] = value;

    EXPECT_THROW(listener.loadFromJSON(data), RefusedPayload) << value.dump();
    EXPECT_FALSE(listener.isActive());
  }

  // Positive control: a bool applies.
  listener.loadFromJSON(nlohmann::json{ { "active", true } });
  EXPECT_TRUE(listener.isActive());
}

TEST(AudioListener, ATruncatedWirePayloadThrowsAndAssignsNothing)
{
  const net::Message empty(net::MessageType::undefined);
  net::MessageReader emptyReader(empty);

  AudioListener listener;
  EXPECT_ANY_THROW(listener.unpack(emptyReader));
  EXPECT_TRUE(listener.isActive());

  // Positive control: the one byte applies.
  net::Message full(net::MessageType::undefined);
  full.write(false);
  net::MessageReader reader(full);
  listener.unpack(reader);
  EXPECT_FALSE(listener.isActive());
}

TEST(AudioListener, StopRestoresTheAuthoredValue)
{
  AudioListener listener;
  listener.start();
  listener.setActive(false);
  EXPECT_FALSE(listener.isActive());
  EXPECT_TRUE(listener.serialize().at("active").get<bool>());

  listener.stop();
  EXPECT_TRUE(listener.isActive());
}

TEST(AudioListener, ARunningObjectsSnapshotKeepsTheLiveValue)
{
  const auto source = fixtures::makeScene();
  const auto sourceObject = fixtures::addObject(source, "Ears");
  const auto sourceListener = std::make_shared<AudioListener>();
  sourceObject->addComponent(sourceListener);
  source.objectManager->start();
  sourceListener->setActive(false);

  net::Message message(net::MessageType::undefined);
  sourceObject->pack(message);

  const auto target = fixtures::makeScene();
  const auto targetObject = fixtures::addObject(target, "Ears");
  targetObject->addComponent(std::make_shared<AudioListener>());
  target.objectManager->start();

  net::MessageReader reader(message);
  targetObject->unpack(reader);

  const auto received = targetObject->getComponent<AudioListener>(ComponentType::audioListener);
  ASSERT_NE(received, nullptr);
  EXPECT_FALSE(received->isActive());
}
