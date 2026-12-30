#include <gtest/gtest.h>

#include "ParticleDescription.h"

#include <WorldUnits.h>
#include <nlohmann/json.hpp>
#include <cmath>
#include <limits>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <uuid.h>
#include <vector>

namespace {
  using json = nlohmann::json;

  constexpr float pi = 3.14159265f;

  std::string joined(const std::vector<std::string>& problems)
  {
    std::string text;
    for (const auto& problem : problems)
    {
      text += problem + "; ";
    }
    return text;
  }

  void expectValid(const vke::ParticleEmitterDescription& description)
  {
    const auto problems = vke::findParticleEmitterProblems(description);
    EXPECT_TRUE(problems.empty()) << joined(problems);
  }

  void loadLayer(const json& layer, ParticleLayer& out)
  {
    const auto effect = ParticleEffect::loadFromJSON({{"version", 1}, {"layers", json::array({layer})}}, nullptr);
    ASSERT_TRUE(effect.has_value());
    out = effect->layers.front();
  }

  uuids::uuid objectA()
  {
    return uuids::uuid::from_string("123e4567-e89b-12d3-a456-426614174000").value();
  }
}

TEST(ParticleDescriptionTest, LayerMapsEmissionShapeAndRanges)
{
  ParticleLayer layer;
  layer.bursts = {{0.5f, 20}};
  layer.rotation = {-90.0f, 180.0f};
  layer.angularVelocity = {10.0f, 20.0f};
  layer.emitFromSurface = true;
  layer.randomDirection = true;
  layer.looping = false;
  layer.prewarm = true;

  const auto description = describeParticleLayer(layer, nullptr);

  EXPECT_EQ(description.maxParticles, layer.maxParticles);
  EXPECT_FLOAT_EQ(description.duration, layer.duration);
  EXPECT_FALSE(description.looping);
  EXPECT_TRUE(description.prewarm);
  EXPECT_FLOAT_EQ(description.rate, layer.rate);
  ASSERT_EQ(description.bursts.size(), 1u);
  EXPECT_FLOAT_EQ(description.bursts[0].time, 0.5f);
  EXPECT_EQ(description.bursts[0].count, 20u);

  EXPECT_EQ(description.shape.type, vke::ParticleEmitterShape::cone);
  EXPECT_FLOAT_EQ(description.shape.radius, layer.radius);
  EXPECT_NEAR(description.shape.coneAngle, 25.0f * pi / 180.0f, 1e-5f);
  EXPECT_TRUE(description.shape.surfaceOnly);
  EXPECT_TRUE(description.shape.randomDirection);

  EXPECT_FLOAT_EQ(description.lifetime.min, layer.lifetime.min);
  EXPECT_FLOAT_EQ(description.lifetime.max, layer.lifetime.max);
  EXPECT_FLOAT_EQ(description.speed.min, layer.speed.min);
  EXPECT_FLOAT_EQ(description.speed.max, layer.speed.max);
  EXPECT_FLOAT_EQ(description.size.min, layer.size.min);
  EXPECT_FLOAT_EQ(description.size.max, layer.size.max);
  EXPECT_NEAR(description.rotation.min, -pi / 2.0f, 1e-5f);
  EXPECT_NEAR(description.rotation.max, pi, 1e-5f);
  EXPECT_NEAR(description.angularVelocity.min, 10.0f * pi / 180.0f, 1e-5f);
  EXPECT_NEAR(description.angularVelocity.max, 20.0f * pi / 180.0f, 1e-5f);

  expectValid(description);
}

TEST(ParticleDescriptionTest, LayerMapsForcesAndFlipbook)
{
  ParticleLayer layer;
  layer.constantForce = {1.0f, 2.0f, 3.0f};
  layer.gravity = 0.5f;
  layer.drag = 0.25f;
  layer.noiseStrength = 2.0f;
  layer.noiseFrequency = 3.0f;
  layer.flipbookColumns = 4;
  layer.flipbookRows = 2;
  layer.flipbookFps = 12.0f;

  const auto description = describeParticleLayer(layer, nullptr);

  EXPECT_FLOAT_EQ(description.gravityMultiplier, 0.5f * worldUnitsPerMeter);
  EXPECT_FLOAT_EQ(description.drag, 0.25f);
  EXPECT_EQ(description.constantForce, glm::vec3(1.0f, 2.0f, 3.0f));
  EXPECT_FLOAT_EQ(description.noiseStrength, 2.0f);
  EXPECT_FLOAT_EQ(description.noiseFrequency, 3.0f);
  EXPECT_EQ(description.flipbook.columns, 4u);
  EXPECT_EQ(description.flipbook.rows, 2u);
  EXPECT_FLOAT_EQ(description.flipbook.frameRate, 12.0f);

  expectValid(description);
}

TEST(ParticleDescriptionTest, BoxExtentsBecomeFullSize)
{
  ParticleLayer layer;
  layer.shape = ParticleShape::box;
  layer.boxExtents = {0.5f, 1.0f, 2.0f};

  const auto description = describeParticleLayer(layer, nullptr);

  EXPECT_EQ(description.shape.type, vke::ParticleEmitterShape::box);
  EXPECT_EQ(description.shape.boxSize, glm::vec3(1.0f, 2.0f, 4.0f));
}

TEST(ParticleDescriptionTest, ValidatorReportsABrokenDescription)
{
  auto description = describeParticleLayer(ParticleLayer{}, nullptr);
  expectValid(description);

  description.duration = 0.0f;

  EXPECT_FALSE(vke::findParticleEmitterProblems(description).empty());
}

TEST(ParticleDescriptionTest, EmptyColorOverLifeFadesWhiteOut)
{
  ParticleLayer layer;
  ASSERT_TRUE(layer.colorOverLife.empty());

  const auto description = describeParticleLayer(layer, nullptr);

  ASSERT_EQ(description.colorOverLife.size(), 2u);
  EXPECT_FLOAT_EQ(description.colorOverLife[0].time, 0.0f);
  EXPECT_EQ(description.colorOverLife[0].color, glm::vec4(1.0f));
  EXPECT_FLOAT_EQ(description.colorOverLife[1].time, 1.0f);
  EXPECT_EQ(description.colorOverLife[1].color, glm::vec4(1.0f, 1.0f, 1.0f, 0.0f));
  expectValid(description);
}

TEST(ParticleDescriptionTest, KeysCopyWithTimeRenamed)
{
  ParticleLayer layer;
  layer.colorOverLife = {{0.0f, {1.0f, 0.5f, 0.25f, 1.0f}}, {0.75f, {0.0f, 2.0f, 4.0f, 0.5f}}};
  layer.sizeOverLife = {{0.0f, 0.5f}, {1.0f, 3.0f}};
  layer.speedOverLife = {{0.25f, 2.0f}};

  const auto description = describeParticleLayer(layer, nullptr);

  ASSERT_EQ(description.colorOverLife.size(), 2u);
  EXPECT_FLOAT_EQ(description.colorOverLife[1].time, 0.75f);
  EXPECT_EQ(description.colorOverLife[1].color, glm::vec4(0.0f, 2.0f, 4.0f, 0.5f));
  ASSERT_EQ(description.sizeOverLife.size(), 2u);
  EXPECT_FLOAT_EQ(description.sizeOverLife[1].time, 1.0f);
  EXPECT_FLOAT_EQ(description.sizeOverLife[1].value, 3.0f);
  ASSERT_EQ(description.speedOverLife.size(), 1u);
  EXPECT_FLOAT_EQ(description.speedOverLife[0].time, 0.25f);
  EXPECT_FLOAT_EQ(description.speedOverLife[0].value, 2.0f);
  expectValid(description);
}

TEST(ParticleDescriptionTest, EveryEnumValueMapsToItsNamesake)
{
  const std::vector<std::pair<ParticleShape, vke::ParticleEmitterShape>> shapes = {
    {ParticleShape::point, vke::ParticleEmitterShape::point}, {ParticleShape::sphere, vke::ParticleEmitterShape::sphere},
    {ParticleShape::cone, vke::ParticleEmitterShape::cone}, {ParticleShape::box, vke::ParticleEmitterShape::box}};
  for (const auto& [from, to] : shapes)
  {
    ParticleLayer layer;
    layer.shape = from;
    EXPECT_EQ(describeParticleLayer(layer, nullptr).shape.type, to);
  }

  const std::vector<std::pair<ParticleBlend, vke::ParticleBlend>> blends = {
    {ParticleBlend::alpha, vke::ParticleBlend::alpha}, {ParticleBlend::additive, vke::ParticleBlend::additive}};
  for (const auto& [from, to] : blends)
  {
    ParticleLayer layer;
    layer.blend = from;
    EXPECT_EQ(describeParticleLayer(layer, nullptr).blend, to);
  }

  const std::vector<std::pair<ParticleFacing, vke::ParticleFacing>> facings = {
    {ParticleFacing::camera, vke::ParticleFacing::camera}, {ParticleFacing::velocity, vke::ParticleFacing::velocity},
    {ParticleFacing::horizontal, vke::ParticleFacing::horizontal}};
  for (const auto& [from, to] : facings)
  {
    ParticleLayer layer;
    layer.facing = from;
    EXPECT_EQ(describeParticleLayer(layer, nullptr).facing, to);
  }

  const std::vector<std::pair<ParticleSpace, vke::ParticleSimulationSpace>> spaces = {
    {ParticleSpace::world, vke::ParticleSimulationSpace::world},
    {ParticleSpace::local, vke::ParticleSimulationSpace::local}};
  for (const auto& [from, to] : spaces)
  {
    ParticleLayer layer;
    layer.space = from;
    EXPECT_EQ(describeParticleLayer(layer, nullptr).space, to);
  }
}

TEST(ParticleDescriptionTest, LoadedExtremesStillValidate)
{
  ParticleLayer layer;
  loadLayer({
    {"maxParticles", 1000000}, {"duration", 0.05}, {"rate", 1e9}, {"angle", 500.0}, {"radius", -3.0},
    {"boxExtents", {-1.0, 0.0, 5000.0}},
    {"bursts", {{{"time", 0.05}, {"count", 5}}, {{"time", 0.0}, {"count", 0}}, {{"time", 10.0}, {"count", 3}}}},
    {"lifetime", {{"min", -5.0}, {"max", 100000.0}}},
    {"speed", {{"min", -50.0}, {"max", -10.0}}},
    {"size", {{"min", -1.0}, {"max", 5000.0}}},
    {"rotation", {{"min", -1000.0}, {"max", 1000.0}}},
    {"angularVelocity", {{"min", -1e6}, {"max", 1e6}}},
    {"colorOverLife", {{{"t", 0.9}, {"color", {500.0, -1.0, 2.0, 7.0}}}, {{"t", 0.1}, {"color", {1, 1, 1, 1}}}}},
    {"sizeOverLife", {{{"t", 2.0}, {"value", -4.0}}, {{"t", -1.0}, {"value", 1000.0}}}},
    {"speedOverLife", {{{"t", 0.5}, {"value", -4.0}}}},
    {"gravity", -5000.0}, {"drag", -1.0}, {"noiseStrength", -1.0}, {"noiseFrequency", 0.0},
    {"flipbookColumns", 0}, {"flipbookRows", 1000}, {"flipbookFps", -4.0}}, layer);
  if (HasFatalFailure())
  {
    return;
  }

  const auto description = describeParticleLayer(layer, nullptr);

  expectValid(description);
  // The two bursts clamped onto the end of the 0.05 s cycle are dropped; the one at time 0 stays, its count raised to 1.
  ASSERT_EQ(description.bursts.size(), 1u);
  EXPECT_FLOAT_EQ(description.bursts[0].time, 0.0f);
  EXPECT_GE(description.speed.min, 0.0f);
  EXPECT_LE(description.shape.coneAngle, pi);
}

TEST(ParticleDescriptionTest, ConeAngleBelowPiForAHandBuiltLayer)
{
  ParticleLayer layer;
  layer.angle = 200.0f;

  const auto description = describeParticleLayer(layer, nullptr);

  EXPECT_LT(description.shape.coneAngle, pi);
  EXPECT_GT(description.shape.coneAngle, pi / 2.0f);
  expectValid(description);
}

TEST(ParticleDescriptionTest, BurstsKeepOnlyThoseInsideTheCycle)
{
  ParticleLayer layer;
  layer.duration = 2.0f;
  layer.bursts = {{0.0f, 5}, {1.0f, 0}, {1.5f, 7}, {2.0f, 9}};

  const auto description = describeParticleLayer(layer, nullptr);

  ASSERT_EQ(description.bursts.size(), 2u);
  EXPECT_FLOAT_EQ(description.bursts[0].time, 0.0f);
  EXPECT_EQ(description.bursts[0].count, 5u);
  EXPECT_FLOAT_EQ(description.bursts[1].time, 1.5f);
  EXPECT_EQ(description.bursts[1].count, 7u);
  expectValid(description);
}

TEST(ParticleDescriptionTest, NegativeSpeedClampsToZero)
{
  ParticleLayer layer;
  layer.speed = {-4.0f, 3.0f};

  const auto description = describeParticleLayer(layer, nullptr);

  EXPECT_FLOAT_EQ(description.speed.min, 0.0f);
  EXPECT_FLOAT_EQ(description.speed.max, 3.0f);
  expectValid(description);
}

TEST(ParticleDescriptionTest, HandWrittenLayersWithNonFiniteValuesValidate)
{
  const float nan = std::numeric_limits<float>::quiet_NaN();
  ParticleLayer layer;
  layer.rate = nan;
  layer.radius = nan;
  layer.angle = std::numeric_limits<float>::infinity();
  layer.gravity = nan;
  layer.rotation = {nan, nan};
  layer.colorOverLife = {{nan, {nan, 1.0f, 1.0f, nan}}};

  expectValid(describeParticleLayer(layer, nullptr));
}

TEST(ParticleDescriptionTest, TexturePointerPassesThrough)
{
  EXPECT_EQ(describeParticleLayer(ParticleLayer{}, nullptr).texture, nullptr);

  const auto texture = std::shared_ptr<vke::Texture2D>(reinterpret_cast<vke::Texture2D*>(0x10), [](vke::Texture2D*) {});
  EXPECT_EQ(describeParticleLayer(ParticleLayer{}, texture).texture, texture);
}

TEST(ParticleDescriptionTest, SeedIsStableAndVariesByLayerAndObject)
{
  EXPECT_EQ(particleSeed(objectA(), 0), particleSeed(objectA(), 0));
  EXPECT_NE(particleSeed(objectA(), 0), particleSeed(objectA(), 1));

  const auto other = uuids::uuid::from_string("223e4567-e89b-12d3-a456-426614174000").value();
  EXPECT_NE(particleSeed(objectA(), 0), particleSeed(other, 0));
}

TEST(ParticleDescriptionTest, SeedMatchesTheGoldenValue)
{
  EXPECT_EQ(particleSeed(objectA(), 1), 1480744977u);
}

TEST(ParticleDescriptionTest, FrameDeltaIsClamped)
{
  EXPECT_FLOAT_EQ(clampParticleFrameDelta(0.016), 0.016f);
  EXPECT_FLOAT_EQ(clampParticleFrameDelta(30.0), 0.25f);
  EXPECT_FLOAT_EQ(clampParticleFrameDelta(-1.0), 0.0f);
  EXPECT_FLOAT_EQ(clampParticleFrameDelta(std::numeric_limits<double>::quiet_NaN()), 0.0f);
}

TEST(ParticleDescriptionTest, TheAmountScalesRateBurstsAndCapacity)
{
  ParticleLayer layer;
  layer.rate = 40.0f;
  layer.maxParticles = 1000;
  layer.bursts = {{0.0f, 20}, {0.5f, 1}};

  auto description = describeParticleLayer(layer, nullptr);
  scaleParticleAmount(description, 0.25f);

  EXPECT_FLOAT_EQ(description.rate, 10.0f);
  EXPECT_EQ(description.maxParticles, 250u);
  ASSERT_EQ(description.bursts.size(), 2u);
  EXPECT_EQ(description.bursts[0].count, 5u);
  // A burst that had a particle keeps one.
  EXPECT_EQ(description.bursts[1].count, 1u);
  expectValid(description);
}

TEST(ParticleDescriptionTest, ATinyCapacityKeepsOneParticle)
{
  ParticleLayer layer;
  layer.maxParticles = 1;

  auto description = describeParticleLayer(layer, nullptr);
  scaleParticleAmount(description, 0.25f);

  EXPECT_EQ(description.maxParticles, 1u);
  expectValid(description);
}

TEST(ParticleDescriptionTest, AFullOrUnreadableAmountChangesNothing)
{
  ParticleLayer layer;
  layer.rate = 40.0f;
  layer.bursts = {{0.0f, 7}};

  for (const float amount : { 1.0f, 2.0f, std::numeric_limits<float>::quiet_NaN() })
  {
    auto description = describeParticleLayer(layer, nullptr);
    scaleParticleAmount(description, amount);

    EXPECT_FLOAT_EQ(description.rate, 40.0f) << amount;
    EXPECT_EQ(description.maxParticles, layer.maxParticles) << amount;
    ASSERT_EQ(description.bursts.size(), 1u);
    EXPECT_EQ(description.bursts[0].count, 7u) << amount;
  }

  auto halved = describeParticleLayer(layer, nullptr);
  scaleParticleAmount(halved, 0.5f);
  EXPECT_FLOAT_EQ(halved.rate, 20.0f);
}
