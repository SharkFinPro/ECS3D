#include <gtest/gtest.h>

#include "ComponentRegistration.h"
#include "ComponentRegistry.h"
#include "TestScene.h"
#include "WireTypes.h"
#include "objects/Object.h"
#include "objects/ObjectManager.h"
#include "objects/components/Component.h"
#include "objects/components/Environment.h"

#include <Protocol.h>
#include <nlohmann/json.hpp>
#include <limits>
#include <memory>

namespace {
  constexpr float notANumber = std::numeric_limits<float>::quiet_NaN();
  constexpr float infinity = std::numeric_limits<float>::infinity();

  // Distinct in every field, and inside every limit.
  [[nodiscard]] SkySettings distinctSky()
  {
    return {
      .zenithColor = { 0.1f, 0.2f, 0.3f },
      .horizonColor = { 0.4f, 0.5f, 0.6f },
      .groundColor = { 0.7f, 0.8f, 0.9f },
      .horizonFalloff = 3.0f,
      .discDirection = { 1.0f, 2.0f, 3.0f },
      .discColor = { 1.5f, 2.5f, 3.5f },
      .discRadius = 4.0f,
      .discGlow = 1.25f,
      .discGlowFalloff = 50.0f,
      .starIntensity = 0.75f,
      .starDensity = 0.5f
    };
  }

  [[nodiscard]] Environment& changed(Environment& environment)
  {
    environment.setSky(distinctSky());
    return environment;
  }
}

TEST(Environment, ItStartsWithTheDefaultSky)
{
  const Environment environment;

  EXPECT_EQ(environment.getType(), ComponentType::environment);
  EXPECT_EQ(environment.getSky(), SkySettings{});
}

TEST(Environment, TheRegistryCreatesOneByItsKeyAndTheTypeMapsAgree)
{
  ComponentRegistry registry;
  registerDataComponents(registry);

  EXPECT_NE(std::dynamic_pointer_cast<Environment>(registry.create("Environment")), nullptr);
  EXPECT_EQ(componentTypeToRegistryKey.at(ComponentType::environment), "Environment");
  EXPECT_EQ(componentTypeToString.at(ComponentType::environment), "Environment");
}

TEST(Environment, ItsJsonAndWireRoundTripEveryField)
{
  Environment source;
  const auto saved = changed(source).serialize();
  EXPECT_EQ(saved.at("type"), "Environment");

  Environment fromJson;
  fromJson.loadFromJSON(saved);
  EXPECT_EQ(fromJson.getSky(), distinctSky());

  net::Message message(net::MessageType::undefined);
  source.pack(message);
  net::MessageReader reader(message);
  EXPECT_EQ(reader.read<ComponentType>(), ComponentType::environment);

  Environment fromWire;
  fromWire.unpack(reader);
  EXPECT_EQ(fromWire.getSky(), distinctSky());
}

TEST(Environment, AnAbsentKeyKeepsTheHeldValue)
{
  Environment environment;
  changed(environment).loadFromJSON({ { "starDensity", 0.25 } });

  SkySettings expected = distinctSky();
  expected.starDensity = 0.25f;
  EXPECT_EQ(environment.getSky(), expected);
}

TEST(Environment, ABadJsonValueKeepsTheHeldValue)
{
  Environment environment;
  changed(environment).loadFromJSON({
    { "zenithColor", { 0.0, nullptr, 0.0 } },
    { "horizonColor", { 0.0, "red", 0.0 } },
    { "horizonFalloff", nullptr },
    { "discRadius", "wide" },
    { "discDirection", { 0.0, 0.0, 0.0 } },
    { "discGlow", 1e300 }
  });

  EXPECT_EQ(environment.getSky(), distinctSky());
}

TEST(Environment, ANonFiniteFieldKeepsTheHeldValueAndTheOthersApply)
{
  Environment environment;
  SkySettings sky = changed(environment).getSky();
  sky.zenithColor.y = notANumber;
  sky.horizonFalloff = infinity;
  sky.discDirection.z = -infinity;
  sky.discRadius = notANumber;
  sky.starDensity = 0.25f;
  environment.setSky(sky);

  SkySettings expected = distinctSky();
  expected.starDensity = 0.25f;
  EXPECT_EQ(environment.getSky(), expected);

  sky = expected;
  sky.discDirection = { 1e-9f, 0.0f, 0.0f };
  environment.setSky(sky);
  EXPECT_EQ(environment.getSky(), expected);
}

TEST(Environment, OutOfRangeValuesAreClamped)
{
  Environment environment;
  environment.setSky({
    .zenithColor = { -1.0f, 2000.0f, 0.5f },
    .horizonFalloff = 0.0f,
    .discRadius = 180.0f,
    .discGlow = 100.0f,
    .discGlowFalloff = 0.0f,
    .starIntensity = -1.0f,
    .starDensity = 2.0f
  });

  const SkySettings sky = environment.getSky();
  EXPECT_EQ(sky.zenithColor, glm::vec3(Environment::minColor, Environment::maxColor, 0.5f));
  EXPECT_EQ(sky.horizonFalloff, Environment::minHorizonFalloff);
  EXPECT_EQ(sky.discRadius, Environment::maxDiscRadius);
  EXPECT_EQ(sky.discGlow, Environment::maxDiscGlow);
  EXPECT_EQ(sky.discGlowFalloff, Environment::minDiscGlowFalloff);
  EXPECT_EQ(sky.starIntensity, Environment::minStarIntensity);
  EXPECT_EQ(sky.starDensity, Environment::maxStarDensity);
}

TEST(Environment, ANonFiniteWirePayloadIsRefusedAndChangesNothing)
{
  Environment source;
  net::Message message(net::MessageType::undefined);
  const SkySettings sky = changed(source).getSky();
  message.write(sky.zenithColor);
  message.write(sky.horizonColor);
  message.write(sky.groundColor);
  message.write(sky.horizonFalloff);
  message.write(sky.discDirection);
  message.write(sky.discColor);
  message.write(sky.discRadius);
  message.write(sky.discGlow);
  message.write(sky.discGlowFalloff);
  message.write(sky.starIntensity);
  message.write(notANumber);

  Environment environment;
  net::MessageReader reader(message);
  EXPECT_THROW(environment.unpack(reader), RefusedPayload);
  EXPECT_EQ(environment.getSky(), SkySettings{});
}

TEST(Environment, ARuntimeChangeIsNotSavedAndStopUndoesIt)
{
  Environment environment;
  environment.start();

  EXPECT_EQ(changed(environment).getSky(), distinctSky());
  EXPECT_EQ(environment.serialize(), Environment().serialize());

  environment.stop();
  EXPECT_EQ(environment.getSky(), SkySettings{});
}
