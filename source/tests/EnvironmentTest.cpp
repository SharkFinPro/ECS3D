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

  [[nodiscard]] FogSettings distinctFog()
  {
    return {
      .color = { 0.15f, 0.25f, 0.35f },
      .density = 0.004f,
      .heightFalloff = 0.05f,
      .baseHeight = -3.0f,
      .anisotropy = -0.4f,
      .maxDistance = 250.0f,
      .ambientIntensity = 1.5f
    };
  }

  void writeSky(net::Message& message, const SkySettings& sky)
  {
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
    message.write(sky.starDensity);
  }

  void writeFog(net::Message& message, const FogSettings& fog)
  {
    message.write(fog.color);
    message.write(fog.density);
    message.write(fog.heightFalloff);
    message.write(fog.baseHeight);
    message.write(fog.anisotropy);
    message.write(fog.maxDistance);
    message.write(fog.ambientIntensity);
  }

  [[nodiscard]] Environment& changed(Environment& environment)
  {
    environment.setSky(distinctSky());
    environment.setFog(distinctFog());
    return environment;
  }
}

TEST(Environment, ItStartsWithTheDefaultSkyAndNoFog)
{
  const Environment environment;

  EXPECT_EQ(environment.getType(), ComponentType::environment);
  EXPECT_EQ(environment.getSky(), SkySettings{});
  EXPECT_EQ(environment.getFog(), FogSettings{});
  EXPECT_EQ(environment.getFog().density, 0.0f);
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
  EXPECT_EQ(fromJson.getFog(), distinctFog());

  net::Message message(net::MessageType::undefined);
  source.pack(message);
  net::MessageReader reader(message);
  EXPECT_EQ(reader.read<ComponentType>(), ComponentType::environment);

  Environment fromWire;
  fromWire.unpack(reader);
  EXPECT_EQ(fromWire.getSky(), distinctSky());
  EXPECT_EQ(fromWire.getFog(), distinctFog());
  EXPECT_EQ(reader.remaining(), 0u);
}

TEST(Environment, AnAbsentKeyKeepsTheHeldValue)
{
  Environment environment;
  changed(environment).loadFromJSON({ { "starDensity", 0.25 } });

  SkySettings expected = distinctSky();
  expected.starDensity = 0.25f;
  EXPECT_EQ(environment.getSky(), expected);
  EXPECT_EQ(environment.getFog(), distinctFog());

  environment.loadFromJSON({ { "fogDensity", 0.25 } });

  FogSettings expectedFog = distinctFog();
  expectedFog.density = 0.25f;
  EXPECT_EQ(environment.getSky(), expected);
  EXPECT_EQ(environment.getFog(), expectedFog);
}

TEST(Environment, JsonSavedWithoutFogLoadsWithNoFog)
{
  Environment source;
  auto saved = changed(source).serialize();

  for (const auto* key : { "fogColor", "fogDensity", "fogHeightFalloff", "fogBaseHeight", "fogAnisotropy",
                           "fogMaxDistance", "fogAmbient" })
  {
    EXPECT_EQ(saved.erase(key), 1u) << key;
  }

  Environment environment;
  environment.loadFromJSON(saved);

  EXPECT_EQ(environment.getSky(), distinctSky());
  EXPECT_EQ(environment.getFog(), FogSettings{});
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
    { "discGlow", 1e300 },
    { "fogColor", { 0.0, "red", 0.0 } },
    { "fogDensity", nullptr },
    { "fogHeightFalloff", "steep" },
    { "fogMaxDistance", 1e300 }
  });

  EXPECT_EQ(environment.getSky(), distinctSky());
  EXPECT_EQ(environment.getFog(), distinctFog());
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

TEST(Environment, ANonFiniteFogFieldKeepsTheHeldValueAndTheOthersApply)
{
  Environment environment;
  FogSettings fog = changed(environment).getFog();
  fog.color.y = notANumber;
  fog.density = infinity;
  fog.heightFalloff = notANumber;
  fog.baseHeight = -infinity;
  fog.anisotropy = notANumber;
  fog.maxDistance = infinity;
  fog.ambientIntensity = 0.5f;
  environment.setFog(fog);

  FogSettings expected = distinctFog();
  expected.ambientIntensity = 0.5f;
  EXPECT_EQ(environment.getFog(), expected);
}

TEST(Environment, OutOfRangeFogValuesAreClamped)
{
  Environment environment;
  environment.setFog({
    .color = { -1.0f, 2.0f, 0.5f },
    .density = 100.0f,
    .heightFalloff = -1.0f,
    .baseHeight = -2e6f,
    .anisotropy = 1.0f,
    .maxDistance = 0.0f,
    .ambientIntensity = 1000.0f
  });

  const FogSettings fog = environment.getFog();
  EXPECT_EQ(fog.color, glm::vec3(Environment::minFogColor, Environment::maxFogColor, 0.5f));
  EXPECT_EQ(fog.density, Environment::maxFogDensity);
  EXPECT_EQ(fog.heightFalloff, Environment::minFogHeightFalloff);
  EXPECT_EQ(fog.baseHeight, Environment::minFogBaseHeight);
  EXPECT_EQ(fog.anisotropy, Environment::maxFogAnisotropy);
  EXPECT_EQ(fog.maxDistance, Environment::minFogDistance);
  EXPECT_EQ(fog.ambientIntensity, Environment::maxFogAmbient);
}

TEST(Environment, ANonFiniteWirePayloadIsRefusedAndChangesNothing)
{
  Environment source;
  net::Message message(net::MessageType::undefined);
  SkySettings sky = changed(source).getSky();
  sky.starDensity = notANumber;
  writeSky(message, sky);
  writeFog(message, distinctFog());

  Environment environment;
  net::MessageReader reader(message);
  EXPECT_THROW(environment.unpack(reader), RefusedPayload);
  EXPECT_EQ(environment.getSky(), SkySettings{});
  EXPECT_EQ(environment.getFog(), FogSettings{});
}

TEST(Environment, ANonFiniteFogInAWirePayloadLeavesTheSkyAndTheFogUnchanged)
{
  FogSettings fog = distinctFog();
  fog.ambientIntensity = notANumber;

  net::Message message(net::MessageType::undefined);
  writeSky(message, distinctSky());
  writeFog(message, fog);

  Environment environment;
  net::MessageReader reader(message);
  EXPECT_THROW(environment.unpack(reader), RefusedPayload);
  EXPECT_EQ(environment.getSky(), SkySettings{});
  EXPECT_EQ(environment.getFog(), FogSettings{});
}

TEST(Environment, ARuntimeChangeIsNotSavedAndStopUndoesIt)
{
  Environment environment;
  environment.start();

  EXPECT_EQ(changed(environment).getSky(), distinctSky());
  EXPECT_EQ(environment.getFog(), distinctFog());
  EXPECT_EQ(environment.serialize(), Environment().serialize());

  environment.stop();
  EXPECT_EQ(environment.getSky(), SkySettings{});
  EXPECT_EQ(environment.getFog(), FogSettings{});
}
