#include <gtest/gtest.h>

#include "particles/ParticleEffect.h"

#include <nlohmann/json.hpp>
#include <algorithm>
#include <limits>
#include <optional>
#include <string>
#include <uuid.h>
#include <vector>

namespace {
  using json = nlohmann::json;

  json bodyWith(const json& layer)
  {
    return {{"version", 1}, {"layers", json::array({layer})}};
  }

  struct Loaded {
    std::optional<ParticleEffect> effect;
    std::vector<std::string> warnings;
  };

  Loaded load(const json& body)
  {
    Loaded loaded;
    loaded.effect = ParticleEffect::loadFromJSON(body, &loaded.warnings);
    return loaded;
  }

  Loaded loadLayer(const json& layer)
  {
    return load(bodyWith(layer));
  }

  const ParticleLayer& firstLayer(const Loaded& loaded)
  {
    return loaded.effect.value().layers.at(0);
  }

  bool warned(const Loaded& loaded, const std::string& text)
  {
    return std::any_of(loaded.warnings.begin(), loaded.warnings.end(), [&](const std::string& warning)
    {
      return warning.find(text) != std::string::npos;
    });
  }

  ParticleLayer customLayer()
  {
    ParticleLayer layer;
    layer.name = "Sparks";
    layer.maxParticles = 4096;
    layer.duration = 5.5f;
    layer.looping = false;
    layer.prewarm = true;
    layer.rate = 12.5f;
    layer.bursts = {{0.5f, 20}, {2.0f, 7}};
    layer.shape = ParticleShape::box;
    layer.radius = 2.0f;
    layer.angle = 45.0f;
    layer.boxExtents = {1.0f, 2.0f, 3.0f};
    layer.emitFromSurface = true;
    layer.randomDirection = true;
    layer.lifetime = {0.5f, 2.5f};
    layer.speed = {-3.0f, 6.0f};
    layer.size = {0.1f, 0.9f};
    layer.rotation = {-90.0f, 90.0f};
    layer.angularVelocity = {-45.0f, 45.0f};
    layer.colorOverLife = {{0.0f, {1.0f, 0.5f, 0.25f, 1.0f}}, {1.0f, {4.0f, 2.0f, 0.0f, 0.0f}}};
    layer.sizeOverLife = {{0.0f, 0.5f}, {1.0f, 2.0f}};
    layer.speedOverLife = {{0.25f, 1.5f}};
    layer.gravity = -9.5f;
    layer.drag = 0.75f;
    layer.constantForce = {1.0f, -2.0f, 3.0f};
    layer.noiseStrength = 4.0f;
    layer.noiseFrequency = 2.5f;
    layer.texture = uuids::uuid::from_string("123e4567-e89b-12d3-a456-426614174000").value();
    layer.flipbookColumns = 4;
    layer.flipbookRows = 8;
    layer.flipbookFps = 24.0f;
    layer.blend = ParticleBlend::additive;
    layer.facing = ParticleFacing::velocity;
    layer.space = ParticleSpace::local;
    return layer;
  }

  ParticleEffect effectOf(const std::vector<ParticleLayer>& layers)
  {
    ParticleEffect effect;
    effect.layers = layers;
    return effect;
  }

  ParticleLayer oneShot(const float rate, const std::vector<ParticleBurst>& bursts, const float duration = 2.0f,
                        const float lifetimeMax = 1.5f)
  {
    ParticleLayer layer;
    layer.looping = false;
    layer.rate = rate;
    layer.bursts = bursts;
    layer.duration = duration;
    layer.lifetime = {0.5f, lifetimeMax};
    return layer;
  }
}

TEST(ParticleEffectTest, DefaultLayerRoundTrips)
{
  const auto effect = effectOf({ParticleLayer{}});
  const auto serialized = effect.serialize();

  const auto loaded = load(serialized);

  ASSERT_TRUE(loaded.effect.has_value());
  EXPECT_TRUE(loaded.warnings.empty());
  EXPECT_EQ(loaded.effect->serialize(), serialized);
  EXPECT_EQ(serialized.at("version"), 1);
  EXPECT_FALSE(serialized.at("layers").at(0).contains("texture"));
}

TEST(ParticleEffectTest, CustomLayerRoundTrips)
{
  const auto layer = customLayer();
  const auto serialized = effectOf({layer}).serialize();

  const auto loaded = load(serialized);

  ASSERT_TRUE(loaded.effect.has_value());
  EXPECT_TRUE(loaded.warnings.empty());
  EXPECT_EQ(loaded.effect->serialize(), serialized);
  const auto& back = firstLayer(loaded);
  EXPECT_EQ(back.name, "Sparks");
  EXPECT_EQ(back.texture, layer.texture);
  EXPECT_EQ(back.shape, ParticleShape::box);
  EXPECT_EQ(back.blend, ParticleBlend::additive);
  EXPECT_EQ(back.facing, ParticleFacing::velocity);
  EXPECT_EQ(back.space, ParticleSpace::local);
  ASSERT_EQ(back.bursts.size(), 2u);
  EXPECT_EQ(back.bursts[1].count, 7u);
  ASSERT_EQ(back.colorOverLife.size(), 2u);
  EXPECT_FLOAT_EQ(back.colorOverLife[1].color.r, 4.0f);
  EXPECT_EQ(back.sizeOverLife.size(), 2u);
  EXPECT_EQ(back.speedOverLife.size(), 1u);
  EXPECT_EQ(serialized.at("layers").at(0).at("shape"), "box");
  EXPECT_EQ(serialized.at("layers").at(0).at("texture"), "123e4567-e89b-12d3-a456-426614174000");
}

TEST(ParticleEffectTest, InRangeValuesProduceNoWarnings)
{
  const auto loaded = loadLayer({{"maxParticles", 500}, {"duration", 3.0}, {"rate", 10.0}, {"radius", 1.0},
                                 {"speed", {{"min", 1.0}, {"max", 2.0}}}});

  ASSERT_TRUE(loaded.effect.has_value());
  EXPECT_TRUE(loaded.warnings.empty());
  EXPECT_EQ(firstLayer(loaded).maxParticles, 500u);
  EXPECT_FLOAT_EQ(firstLayer(loaded).duration, 3.0f);
}

TEST(ParticleEffectTest, EmissionAndShapeValuesClamp)
{
  const auto loaded = loadLayer({{"maxParticles", 1000000}, {"duration", 100000.0}, {"rate", -5.0},
                                 {"radius", 5000.0}, {"angle", 120.0}, {"boxExtents", {-1.0, 2.0, 5000.0}}});

  ASSERT_TRUE(loaded.effect.has_value());
  const auto& layer = firstLayer(loaded);
  EXPECT_EQ(layer.maxParticles, ParticleEffect::maxParticlesPerLayer);
  EXPECT_FLOAT_EQ(layer.duration, ParticleLayer::maxDuration);
  EXPECT_FLOAT_EQ(layer.rate, 0.0f);
  EXPECT_FLOAT_EQ(layer.radius, ParticleLayer::maxRadius);
  EXPECT_FLOAT_EQ(layer.angle, ParticleLayer::maxAngle);
  EXPECT_FLOAT_EQ(layer.boxExtents.x, 0.0f);
  EXPECT_FLOAT_EQ(layer.boxExtents.y, 2.0f);
  EXPECT_FLOAT_EQ(layer.boxExtents.z, ParticleLayer::maxExtent);
  EXPECT_TRUE(warned(loaded, "layer 0 maxParticles"));
  EXPECT_TRUE(warned(loaded, "layer 0 duration"));
  EXPECT_TRUE(warned(loaded, "layer 0 rate"));
  EXPECT_TRUE(warned(loaded, "layer 0 radius"));
  EXPECT_TRUE(warned(loaded, "layer 0 angle"));
  EXPECT_TRUE(warned(loaded, "layer 0 boxExtents"));
}

TEST(ParticleEffectTest, MinimumsClamp)
{
  const auto loaded = loadLayer({{"maxParticles", 0}, {"duration", 0.0}, {"noiseFrequency", 0.0},
                                 {"flipbookColumns", 0}, {"flipbookRows", 100}, {"flipbookFps", 1000.0}});

  const auto& layer = firstLayer(loaded);
  EXPECT_EQ(layer.maxParticles, 1u);
  EXPECT_FLOAT_EQ(layer.duration, ParticleLayer::minDuration);
  EXPECT_FLOAT_EQ(layer.noiseFrequency, ParticleLayer::minNoiseFrequency);
  EXPECT_EQ(layer.flipbookColumns, 1u);
  EXPECT_EQ(layer.flipbookRows, ParticleLayer::maxFlipbookCells);
  EXPECT_FLOAT_EQ(layer.flipbookFps, ParticleLayer::maxFlipbookFps);
  EXPECT_TRUE(warned(loaded, "maxParticles"));
  EXPECT_TRUE(warned(loaded, "duration"));
  EXPECT_TRUE(warned(loaded, "noiseFrequency"));
  EXPECT_TRUE(warned(loaded, "flipbookColumns"));
  EXPECT_TRUE(warned(loaded, "flipbookRows"));
  EXPECT_TRUE(warned(loaded, "flipbookFps"));
}

TEST(ParticleEffectTest, ForcesClamp)
{
  const auto loaded = loadLayer({{"gravity", -5000.0}, {"drag", 500.0}, {"constantForce", {9999.0, 0.0, -9999.0}},
                                 {"noiseStrength", 5000.0}, {"noiseFrequency", 500.0}});

  const auto& layer = firstLayer(loaded);
  EXPECT_FLOAT_EQ(layer.gravity, -ParticleLayer::maxForce);
  EXPECT_FLOAT_EQ(layer.drag, ParticleLayer::maxDrag);
  EXPECT_FLOAT_EQ(layer.constantForce.x, ParticleLayer::maxForce);
  EXPECT_FLOAT_EQ(layer.constantForce.y, 0.0f);
  EXPECT_FLOAT_EQ(layer.constantForce.z, -ParticleLayer::maxForce);
  EXPECT_FLOAT_EQ(layer.noiseStrength, ParticleLayer::maxNoiseStrength);
  EXPECT_FLOAT_EQ(layer.noiseFrequency, ParticleLayer::maxNoiseFrequency);
  EXPECT_TRUE(warned(loaded, "gravity"));
  EXPECT_TRUE(warned(loaded, "drag"));
  EXPECT_TRUE(warned(loaded, "constantForce"));
  EXPECT_TRUE(warned(loaded, "noiseStrength"));
  EXPECT_TRUE(warned(loaded, "noiseFrequency"));

  const auto inRange = loadLayer({{"gravity", -9.5}, {"drag", 0.5}, {"constantForce", {1.0, 0.0, -1.0}},
                                  {"noiseStrength", 2.0}, {"noiseFrequency", 3.0}});
  EXPECT_TRUE(inRange.warnings.empty());
  EXPECT_FLOAT_EQ(firstLayer(inRange).gravity, -9.5f);
  EXPECT_FLOAT_EQ(firstLayer(inRange).constantForce.z, -1.0f);
}

TEST(ParticleEffectTest, BoundValuesDoNotWarnButRealOvershootDoes)
{
  const auto atBound = loadLayer({{"duration", 0.05}});
  EXPECT_TRUE(atBound.warnings.empty());
  EXPECT_EQ(firstLayer(atBound).duration, ParticleLayer::minDuration);

  const auto below = loadLayer({{"duration", 0.04}});
  EXPECT_TRUE(warned(below, "duration"));
  EXPECT_EQ(firstLayer(below).duration, ParticleLayer::minDuration);

  const auto huge = loadLayer({{"rate", 1e300}, {"gravity", -1e300}});
  EXPECT_TRUE(warned(huge, "rate"));
  EXPECT_TRUE(warned(huge, "gravity"));
  EXPECT_FLOAT_EQ(firstLayer(huge).rate, ParticleLayer::maxRate);
  EXPECT_FLOAT_EQ(firstLayer(huge).gravity, -ParticleLayer::maxForce);
}

TEST(ParticleEffectTest, FractionalCountsWarnAndTruncate)
{
  const auto loaded = loadLayer({{"maxParticles", 10.9}, {"flipbookColumns", 2.0}});

  EXPECT_EQ(firstLayer(loaded).maxParticles, 10u);
  EXPECT_EQ(firstLayer(loaded).flipbookColumns, 2u);
  EXPECT_TRUE(warned(loaded, "maxParticles: not a whole number"));
  EXPECT_FALSE(warned(loaded, "flipbookColumns"));
}

TEST(ParticleEffectTest, RangesClamp)
{
  const auto loaded = loadLayer({{"lifetime", {{"min", 0.0}, {"max", 99999.0}}},
                                 {"speed", {{"min", -5000.0}, {"max", 5000.0}}},
                                 {"size", {{"min", -1.0}, {"max", 5000.0}}},
                                 {"rotation", {{"min", -720.0}, {"max", 720.0}}},
                                 {"angularVelocity", {{"min", -9000.0}, {"max", 9000.0}}}});

  const auto& layer = firstLayer(loaded);
  EXPECT_FLOAT_EQ(layer.lifetime.min, ParticleLayer::minLifetime);
  EXPECT_FLOAT_EQ(layer.lifetime.max, ParticleLayer::maxLifetime);
  EXPECT_FLOAT_EQ(layer.speed.min, -ParticleLayer::maxSpeed);
  EXPECT_FLOAT_EQ(layer.speed.max, ParticleLayer::maxSpeed);
  EXPECT_FLOAT_EQ(layer.size.min, 0.0f);
  EXPECT_FLOAT_EQ(layer.size.max, ParticleLayer::maxSize);
  EXPECT_FLOAT_EQ(layer.rotation.min, -ParticleLayer::maxRotation);
  EXPECT_FLOAT_EQ(layer.rotation.max, ParticleLayer::maxRotation);
  EXPECT_FLOAT_EQ(layer.angularVelocity.min, -ParticleLayer::maxAngularVelocity);
  EXPECT_FLOAT_EQ(layer.angularVelocity.max, ParticleLayer::maxAngularVelocity);
  EXPECT_TRUE(warned(loaded, "lifetime.min"));
  EXPECT_TRUE(warned(loaded, "speed.max"));
  EXPECT_TRUE(warned(loaded, "size.min"));
  EXPECT_TRUE(warned(loaded, "rotation.min"));
  EXPECT_TRUE(warned(loaded, "angularVelocity.max"));
}

TEST(ParticleEffectTest, RangeWithMinAboveMaxIsSwapped)
{
  const auto loaded = loadLayer({{"size", {{"min", 3.0}, {"max", 1.0}}}});

  EXPECT_FLOAT_EQ(firstLayer(loaded).size.min, 1.0f);
  EXPECT_FLOAT_EQ(firstLayer(loaded).size.max, 3.0f);
  EXPECT_TRUE(warned(loaded, "layer 0 size"));

  const auto ordered = loadLayer({{"size", {{"min", 1.0}, {"max", 3.0}}}});
  EXPECT_TRUE(ordered.warnings.empty());
}

TEST(ParticleEffectTest, BurstValuesClampToTheClampedDuration)
{
  const auto loaded = loadLayer({{"duration", 2.0}, {"bursts", {{{"time", 10.0}, {"count", 0}},
                                                                 {{"time", -1.0}, {"count", 999999}},
                                                                 {{"time", 1.0}, {"count", 5}}}}});

  const auto& bursts = firstLayer(loaded).bursts;
  ASSERT_EQ(bursts.size(), 3u);
  EXPECT_FLOAT_EQ(bursts[0].time, 0.0f);
  EXPECT_EQ(bursts[0].count, ParticleLayer::maxBurstCount);
  EXPECT_FLOAT_EQ(bursts[1].time, 1.0f);
  EXPECT_EQ(bursts[1].count, 5u);
  EXPECT_FLOAT_EQ(bursts[2].time, 2.0f);
  EXPECT_EQ(bursts[2].count, 1u);
  EXPECT_TRUE(warned(loaded, "bursts[0].time"));
  EXPECT_TRUE(warned(loaded, "bursts[0].count"));
  EXPECT_FALSE(warned(loaded, "bursts[2]"));
}

TEST(ParticleEffectTest, CurveAndColorKeysClamp)
{
  const auto loaded = loadLayer({
    {"sizeOverLife", {{{"t", 2.0}, {"value", 500.0}}}},
    {"speedOverLife", {{{"t", -1.0}, {"value", -4.0}}}},
    {"colorOverLife", {{{"t", 3.0}, {"color", {500.0, -1.0, 1.0, 7.0}}}}}});

  const auto& layer = firstLayer(loaded);
  EXPECT_FLOAT_EQ(layer.sizeOverLife.at(0).t, 1.0f);
  EXPECT_FLOAT_EQ(layer.sizeOverLife.at(0).value, ParticleLayer::maxOverLifeValue);
  EXPECT_FLOAT_EQ(layer.speedOverLife.at(0).t, 0.0f);
  EXPECT_FLOAT_EQ(layer.speedOverLife.at(0).value, 0.0f);
  const auto& key = layer.colorOverLife.at(0);
  EXPECT_FLOAT_EQ(key.t, 1.0f);
  EXPECT_FLOAT_EQ(key.color.r, ParticleLayer::maxColorChannel);
  EXPECT_FLOAT_EQ(key.color.g, 0.0f);
  EXPECT_FLOAT_EQ(key.color.b, 1.0f);
  EXPECT_FLOAT_EQ(key.color.a, 1.0f);
  EXPECT_TRUE(warned(loaded, "sizeOverLife[0].value"));
  EXPECT_TRUE(warned(loaded, "speedOverLife[0].t"));
  EXPECT_TRUE(warned(loaded, "colorOverLife[0].t"));
  EXPECT_TRUE(warned(loaded, "colorOverLife[0].color"));

  const auto inRange = loadLayer({{"colorOverLife", {{{"t", 0.5}, {"color", {4.0, 2.0, 1.0, 0.5}}}}}});
  EXPECT_TRUE(inRange.warnings.empty());
  EXPECT_FLOAT_EQ(firstLayer(inRange).colorOverLife.at(0).color.r, 4.0f);
}

TEST(ParticleEffectTest, NameRules)
{
  const auto empty = loadLayer({{"name", ""}});
  EXPECT_EQ(firstLayer(empty).name, "Layer");
  EXPECT_TRUE(empty.warnings.empty());

  const auto longName = loadLayer({{"name", std::string(100, 'x')}});
  EXPECT_EQ(firstLayer(longName).name.size(), ParticleLayer::maxNameLength);
  EXPECT_TRUE(warned(longName, "name"));

  const auto fine = loadLayer({{"name", std::string(64, 'y')}});
  EXPECT_EQ(firstLayer(fine).name.size(), 64u);
  EXPECT_TRUE(fine.warnings.empty());
}

TEST(ParticleEffectTest, LongNameIsCutOnACodePointBoundary)
{
  const std::string name = std::string(63, 'a') + "\xC3\xA9";

  const auto loaded = loadLayer({{"name", name}});

  ASSERT_TRUE(loaded.effect.has_value());
  EXPECT_EQ(firstLayer(loaded).name, std::string(63, 'a'));
  EXPECT_TRUE(warned(loaded, "name"));
  EXPECT_NO_THROW((void)loaded.effect->serialize().dump());

  const std::string fits = std::string(62, 'a') + "\xC3\xA9";
  const auto kept = loadLayer({{"name", fits}});
  EXPECT_EQ(firstLayer(kept).name, fits);
  EXPECT_TRUE(kept.warnings.empty());
}

TEST(ParticleEffectTest, ExtraLayersBurstsAndKeysAreDropped)
{
  json layers = json::array();
  for (int i = 0; i < 9; ++i)
  {
    layers.push_back({{"name", "L" + std::to_string(i)}});
  }

  const auto tooMany = load({{"layers", layers}});
  ASSERT_TRUE(tooMany.effect.has_value());
  EXPECT_EQ(tooMany.effect->layers.size(), ParticleEffect::maxLayers);
  EXPECT_EQ(tooMany.effect->layers.back().name, "L7");
  EXPECT_TRUE(warned(tooMany, "layers"));

  const auto exact = load({{"layers", json::array({json::object(), json::object()})}});
  EXPECT_EQ(exact.effect->layers.size(), 2u);
  EXPECT_TRUE(exact.warnings.empty());

  json bursts = json::array();
  json keys = json::array();
  for (int i = 0; i < 9; ++i)
  {
    bursts.push_back({{"time", 0.1 * i}, {"count", 3}});
    keys.push_back({{"t", 0.1 * i}, {"value", 1.0}});
  }

  const auto loaded = loadLayer({{"bursts", bursts}, {"sizeOverLife", keys}});
  EXPECT_EQ(firstLayer(loaded).bursts.size(), ParticleEffect::maxBursts);
  EXPECT_EQ(firstLayer(loaded).sizeOverLife.size(), ParticleEffect::maxCurveKeys);
  EXPECT_TRUE(warned(loaded, "bursts"));
  EXPECT_TRUE(warned(loaded, "sizeOverLife"));
}

TEST(ParticleEffectTest, BurstsAndKeysAreSortedStably)
{
  const auto loaded = loadLayer({
    {"bursts", {{{"time", 1.5}, {"count", 1}}, {{"time", 0.5}, {"count", 2}}, {{"time", 0.5}, {"count", 3}}}},
    {"sizeOverLife", {{{"t", 1.0}, {"value", 1.0}}, {{"t", 0.0}, {"value", 2.0}}}},
    {"colorOverLife", {{{"t", 0.9}, {"color", {1, 1, 1, 1}}}, {{"t", 0.1}, {"color", {0, 0, 0, 1}}}}}});

  const auto& layer = firstLayer(loaded);
  ASSERT_EQ(layer.bursts.size(), 3u);
  EXPECT_EQ(layer.bursts[0].count, 2u);
  EXPECT_EQ(layer.bursts[1].count, 3u);
  EXPECT_EQ(layer.bursts[2].count, 1u);
  EXPECT_FLOAT_EQ(layer.sizeOverLife[0].value, 2.0f);
  EXPECT_FLOAT_EQ(layer.sizeOverLife[1].value, 1.0f);
  EXPECT_FLOAT_EQ(layer.colorOverLife[0].t, 0.1f);
  EXPECT_TRUE(loaded.warnings.empty());
}

TEST(ParticleEffectTest, NonFiniteInputFallsBackToDefaults)
{
  json layer = {{"rate", nullptr}, {"radius", "wide"}, {"gravity", std::numeric_limits<float>::quiet_NaN()},
                {"speed", {{"min", nullptr}, {"max", 4.0}}}, {"duration", 7.0}};
  layer["boxExtents"] = json::array({1.0, nullptr, 3.0});

  const auto loaded = loadLayer(layer);

  ASSERT_TRUE(loaded.effect.has_value());
  const ParticleLayer defaults;
  const auto& result = firstLayer(loaded);
  EXPECT_FLOAT_EQ(result.rate, defaults.rate);
  EXPECT_FLOAT_EQ(result.radius, defaults.radius);
  EXPECT_FLOAT_EQ(result.gravity, defaults.gravity);
  EXPECT_FLOAT_EQ(result.speed.min, defaults.speed.min);
  EXPECT_FLOAT_EQ(result.speed.max, 4.0f);
  EXPECT_FLOAT_EQ(result.boxExtents.y, defaults.boxExtents.y);
  EXPECT_FLOAT_EQ(result.boxExtents.z, 3.0f);
  EXPECT_FLOAT_EQ(result.duration, 7.0f);
  EXPECT_TRUE(warned(loaded, "layer 0 rate"));
  EXPECT_TRUE(warned(loaded, "layer 0 radius"));
  EXPECT_TRUE(warned(loaded, "layer 0 gravity"));
  EXPECT_TRUE(warned(loaded, "speed.min"));
  EXPECT_TRUE(warned(loaded, "boxExtents"));
}

TEST(ParticleEffectTest, MalformedBodiesFail)
{
  const json valid = bodyWith({{"name", "A"}});
  ASSERT_TRUE(load(valid).effect.has_value());

  EXPECT_FALSE(load(json::array({1, 2})).effect.has_value());
  EXPECT_FALSE(load(json(5)).effect.has_value());
  EXPECT_FALSE(load(json(nullptr)).effect.has_value());
  EXPECT_FALSE(load({{"version", 1}}).effect.has_value());
  EXPECT_FALSE(load({{"layers", 3}}).effect.has_value());
  EXPECT_FALSE(load({{"layers", json::array()}}).effect.has_value());

  const auto allBad = load({{"layers", json::array({1, "x", nullptr})}});
  EXPECT_FALSE(allBad.effect.has_value());
  EXPECT_TRUE(warned(allBad, "not an object"));

  const auto mixed = load({{"layers", json::array({1, json::object({{"name", "Kept"}})})}});
  ASSERT_TRUE(mixed.effect.has_value());
  EXPECT_EQ(mixed.effect->layers.size(), 1u);
  EXPECT_EQ(mixed.effect->layers[0].name, "Kept");
  EXPECT_TRUE(warned(mixed, "layer 0"));
}

TEST(ParticleEffectTest, UnknownEnumStringsUseDefaults)
{
  const ParticleLayer defaults;
  const auto loaded = loadLayer({{"shape", "torus"}, {"blend", 3}, {"facing", "sideways"}, {"space", ""}});

  const auto& layer = firstLayer(loaded);
  EXPECT_EQ(layer.shape, defaults.shape);
  EXPECT_EQ(layer.blend, defaults.blend);
  EXPECT_EQ(layer.facing, defaults.facing);
  EXPECT_EQ(layer.space, defaults.space);
  EXPECT_TRUE(warned(loaded, "shape"));
  EXPECT_TRUE(warned(loaded, "blend"));
  EXPECT_TRUE(warned(loaded, "facing"));
  EXPECT_TRUE(warned(loaded, "space"));

  const auto valid = loadLayer({{"shape", "sphere"}, {"blend", "additive"}, {"facing", "horizontal"},
                                {"space", "local"}});
  EXPECT_EQ(firstLayer(valid).shape, ParticleShape::sphere);
  EXPECT_EQ(firstLayer(valid).blend, ParticleBlend::additive);
  EXPECT_EQ(firstLayer(valid).facing, ParticleFacing::horizontal);
  EXPECT_EQ(firstLayer(valid).space, ParticleSpace::local);
  EXPECT_TRUE(valid.warnings.empty());
}

TEST(ParticleEffectTest, TextureHandling)
{
  const auto valid = loadLayer({{"texture", "123e4567-e89b-12d3-a456-426614174000"}});
  EXPECT_TRUE(firstLayer(valid).texture.has_value());
  EXPECT_TRUE(valid.warnings.empty());

  const auto bad = loadLayer({{"texture", "not-a-uuid"}});
  EXPECT_FALSE(firstLayer(bad).texture.has_value());
  EXPECT_TRUE(warned(bad, "texture"));

  const auto wrongType = loadLayer({{"texture", 7}});
  EXPECT_FALSE(firstLayer(wrongType).texture.has_value());
  EXPECT_TRUE(warned(wrongType, "texture"));

  const auto empty = loadLayer({{"texture", ""}});
  EXPECT_FALSE(firstLayer(empty).texture.has_value());
  EXPECT_TRUE(empty.warnings.empty());

  const auto nil = loadLayer({{"texture", "00000000-0000-0000-0000-000000000000"}});
  EXPECT_FALSE(firstLayer(nil).texture.has_value());
  EXPECT_TRUE(warned(nil, "texture"));

  const auto null = loadLayer({{"texture", nullptr}});
  EXPECT_FALSE(firstLayer(null).texture.has_value());
  EXPECT_TRUE(null.warnings.empty());
}

TEST(ParticleEffectTest, VersionHandling)
{
  const json layers = json::array({json::object()});

  const auto missing = load({{"layers", layers}});
  EXPECT_TRUE(missing.effect.has_value());
  EXPECT_TRUE(missing.warnings.empty());

  const auto current = load({{"version", 1}, {"layers", layers}});
  EXPECT_TRUE(current.effect.has_value());
  EXPECT_TRUE(current.warnings.empty());

  const auto newer = load({{"version", 2}, {"layers", layers}});
  EXPECT_TRUE(newer.effect.has_value());
  EXPECT_TRUE(warned(newer, "version"));

  const auto notNumber = load({{"version", "one"}, {"layers", layers}});
  EXPECT_TRUE(notNumber.effect.has_value());
  EXPECT_TRUE(warned(notNumber, "version"));
}

TEST(ParticleEffectTest, NullWarningsPointerIsSafe)
{
  const json body = bodyWith({{"rate", 1e9}, {"shape", "torus"}, {"name", std::string(100, 'x')}});

  const auto effect = ParticleEffect::loadFromJSON(body, nullptr);

  ASSERT_TRUE(effect.has_value());
  EXPECT_FLOAT_EQ(effect->layers[0].rate, ParticleLayer::maxRate);
  EXPECT_FALSE(ParticleEffect::loadFromJSON(json::array(), nullptr).has_value());
}

TEST(ParticleEffectTest, FiniteDurationIsNulloptWhenAnyLayerLoops)
{
  ParticleLayer looping;
  EXPECT_FALSE(effectOf({looping}).finiteDuration().has_value());
  EXPECT_FALSE(effectOf({oneShot(10.0f, {}), looping}).finiteDuration().has_value());
  EXPECT_TRUE(effectOf({oneShot(10.0f, {})}).finiteDuration().has_value());
}

TEST(ParticleEffectTest, FiniteDurationUsesRateDurationOrLatestBurst)
{
  EXPECT_FLOAT_EQ(effectOf({oneShot(10.0f, {}, 2.0f, 1.5f)}).finiteDuration().value(), 3.5f);
  EXPECT_FLOAT_EQ(effectOf({oneShot(0.0f, {{0.5f, 5}, {1.25f, 5}}, 9.0f, 1.0f)}).finiteDuration().value(), 2.25f);
  EXPECT_FLOAT_EQ(effectOf({oneShot(10.0f, {{1.0f, 5}}, 2.0f, 1.5f)}).finiteDuration().value(), 3.5f);
  EXPECT_FLOAT_EQ(effectOf({oneShot(10.0f, {}, 2.0f, 1.5f), oneShot(0.0f, {{4.0f, 1}}, 5.0f, 2.0f)})
                    .finiteDuration().value(), 6.0f);
}

TEST(ParticleEffectTest, FiniteDurationIgnoresLayersThatEmitNothing)
{
  EXPECT_FLOAT_EQ(effectOf({oneShot(0.0f, {}, 2.0f, 50.0f)}).finiteDuration().value(), 0.0f);
  EXPECT_FLOAT_EQ(effectOf({oneShot(0.0f, {}, 2.0f, 50.0f), oneShot(10.0f, {}, 1.0f, 1.0f)})
                    .finiteDuration().value(), 2.0f);
  EXPECT_FLOAT_EQ(ParticleEffect{}.finiteDuration().value(), 0.0f);
}
