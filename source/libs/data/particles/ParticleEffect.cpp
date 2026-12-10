#include "ParticleEffect.h"

#include <nlohmann/json.hpp>
#include <algorithm>
#include <array>
#include <cmath>
#include <string_view>

namespace {
  using json = nlohmann::json;

  constexpr int effectVersion = 1;

  struct Context {
    std::vector<std::string>* warnings;
    std::string prefix;

    void warn(const std::string& field, const std::string& message) const
    {
      if (warnings)
      {
        warnings->push_back(prefix + field + ": " + message);
      }
    }
  };

  // A non-finite float saves as json null, so any non-number or non-finite value falls back to the default.
  double readNumber(const json& object, const char* key, const double fallback, const double lo, const double hi,
                    const Context& context, const std::string& field)
  {
    if (!object.contains(key))
    {
      return fallback;
    }

    const auto& value = object.at(key);
    if (!value.is_number())
    {
      context.warn(field, "not a number, using the default");
      return fallback;
    }

    const double number = value.get<double>();
    if (!std::isfinite(number))
    {
      context.warn(field, "not a finite number, using the default");
      return fallback;
    }

    const double clamped = std::clamp(number, lo, hi);
    if (clamped != number)
    {
      context.warn(field, "out of range, clamped");
    }

    return clamped;
  }

  float readFloat(const json& object, const char* key, const float fallback, const float lo, const float hi,
                  const Context& context, const std::string& field)
  {
    return static_cast<float>(readNumber(object, key, fallback, lo, hi, context, field));
  }

  uint32_t readCount(const json& object, const char* key, const uint32_t fallback, const uint32_t lo,
                     const uint32_t hi, const Context& context, const std::string& field)
  {
    return static_cast<uint32_t>(readNumber(object, key, fallback, lo, hi, context, field));
  }

  bool readBool(const json& object, const char* key, const bool fallback, const Context& context)
  {
    if (!object.contains(key))
    {
      return fallback;
    }

    const auto& value = object.at(key);
    if (!value.is_boolean())
    {
      context.warn(key, "not a boolean, using the default");
      return fallback;
    }

    return value.get<bool>();
  }

  template <size_t N>
  std::array<float, N> readFloats(const json& object, const char* key, const std::array<float, N>& fallback,
                                  const std::array<float, N>& lo, const std::array<float, N>& hi,
                                  const Context& context, const std::string& field)
  {
    if (!object.contains(key))
    {
      return fallback;
    }

    const auto& value = object.at(key);
    if (!value.is_array() || value.size() != N)
    {
      context.warn(field, "not an array of the expected size, using the default");
      return fallback;
    }

    std::array<float, N> result{};
    for (size_t i = 0; i < N; ++i)
    {
      json element;
      element["v"] = value.at(i);
      result[i] = readFloat(element, "v", fallback[i], lo[i], hi[i], context, field);
    }

    return result;
  }

  glm::vec3 readVec3(const json& object, const char* key, const glm::vec3& fallback, const float lo, const float hi,
                     const Context& context)
  {
    const auto values = readFloats<3>(object, key, {fallback.x, fallback.y, fallback.z}, {lo, lo, lo}, {hi, hi, hi},
                                      context, key);
    return {values[0], values[1], values[2]};
  }

  ParticleRange readRange(const json& object, const char* key, const ParticleRange& fallback, const float lo,
                          const float hi, const Context& context)
  {
    if (!object.contains(key))
    {
      return fallback;
    }

    const auto& value = object.at(key);
    if (!value.is_object())
    {
      context.warn(key, "not an object, using the default");
      return fallback;
    }

    const std::string field = key;
    ParticleRange range;
    range.min = readFloat(value, "min", fallback.min, lo, hi, context, field + ".min");
    range.max = readFloat(value, "max", fallback.max, lo, hi, context, field + ".max");
    if (range.min > range.max)
    {
      std::swap(range.min, range.max);
      context.warn(field, "min was above max, swapped");
    }

    return range;
  }

  template <typename T>
  T readEnum(const json& object, const char* key, const T fallback, const std::initializer_list<std::string_view> names,
             const Context& context)
  {
    if (!object.contains(key))
    {
      return fallback;
    }

    const auto& value = object.at(key);
    if (value.is_string())
    {
      const auto text = value.get<std::string>();
      size_t index = 0;
      for (const auto name : names)
      {
        if (name == text)
        {
          return static_cast<T>(index);
        }
        ++index;
      }
    }

    context.warn(key, "unknown value, using the default");
    return fallback;
  }

  const json* readArray(const json& object, const char* key, const uint32_t limit, const Context& context)
  {
    if (!object.contains(key))
    {
      return nullptr;
    }

    const auto& value = object.at(key);
    if (!value.is_array())
    {
      context.warn(key, "not an array, ignored");
      return nullptr;
    }

    if (value.size() > limit)
    {
      context.warn(key, "too many entries, extra ones dropped");
    }

    return &value;
  }

  std::vector<ParticleBurst> readBursts(const json& object, const float duration, const Context& context)
  {
    std::vector<ParticleBurst> bursts;
    const auto* array = readArray(object, "bursts", ParticleEffect::maxBursts, context);
    for (size_t i = 0; array && i < array->size() && bursts.size() < ParticleEffect::maxBursts; ++i)
    {
      const auto& entry = array->at(i);
      const std::string field = "bursts[" + std::to_string(i) + "]";
      if (!entry.is_object())
      {
        context.warn(field, "not an object, dropped");
        continue;
      }

      ParticleBurst burst;
      burst.time = readFloat(entry, "time", burst.time, 0.0f, duration, context, field + ".time");
      burst.count = readCount(entry, "count", burst.count, 1, ParticleLayer::maxBurstCount, context, field + ".count");
      bursts.push_back(burst);
    }

    std::stable_sort(bursts.begin(), bursts.end(), [](const ParticleBurst& a, const ParticleBurst& b)
    {
      return a.time < b.time;
    });

    return bursts;
  }

  std::vector<ParticleCurveKey> readCurve(const json& object, const char* key, const Context& context)
  {
    std::vector<ParticleCurveKey> keys;
    const auto* array = readArray(object, key, ParticleEffect::maxCurveKeys, context);
    for (size_t i = 0; array && i < array->size() && keys.size() < ParticleEffect::maxCurveKeys; ++i)
    {
      const auto& entry = array->at(i);
      const std::string field = std::string(key) + "[" + std::to_string(i) + "]";
      if (!entry.is_object())
      {
        context.warn(field, "not an object, dropped");
        continue;
      }

      ParticleCurveKey curveKey;
      curveKey.t = readFloat(entry, "t", curveKey.t, 0.0f, 1.0f, context, field + ".t");
      curveKey.value = readFloat(entry, "value", curveKey.value, 0.0f, ParticleLayer::maxOverLifeValue, context,
                                 field + ".value");
      keys.push_back(curveKey);
    }

    std::stable_sort(keys.begin(), keys.end(), [](const ParticleCurveKey& a, const ParticleCurveKey& b)
    {
      return a.t < b.t;
    });

    return keys;
  }

  std::vector<ParticleColorKey> readColorKeys(const json& object, const Context& context)
  {
    constexpr const char* key = "colorOverLife";
    constexpr float rgb = ParticleLayer::maxColorChannel;

    std::vector<ParticleColorKey> keys;
    const auto* array = readArray(object, key, ParticleEffect::maxCurveKeys, context);
    for (size_t i = 0; array && i < array->size() && keys.size() < ParticleEffect::maxCurveKeys; ++i)
    {
      const auto& entry = array->at(i);
      const std::string field = std::string(key) + "[" + std::to_string(i) + "]";
      if (!entry.is_object())
      {
        context.warn(field, "not an object, dropped");
        continue;
      }

      ParticleColorKey colorKey;
      colorKey.t = readFloat(entry, "t", colorKey.t, 0.0f, 1.0f, context, field + ".t");
      const auto color = readFloats<4>(entry, "color", {1.0f, 1.0f, 1.0f, 1.0f}, {0.0f, 0.0f, 0.0f, 0.0f},
                                       {rgb, rgb, rgb, 1.0f}, context, field + ".color");
      colorKey.color = {color[0], color[1], color[2], color[3]};
      keys.push_back(colorKey);
    }

    std::stable_sort(keys.begin(), keys.end(), [](const ParticleColorKey& a, const ParticleColorKey& b)
    {
      return a.t < b.t;
    });

    return keys;
  }

  std::string readName(const json& object, const Context& context)
  {
    if (!object.contains("name"))
    {
      return "Layer";
    }

    const auto& value = object.at("name");
    if (!value.is_string())
    {
      context.warn("name", "not a string, using the default");
      return "Layer";
    }

    auto name = value.get<std::string>();
    if (name.empty())
    {
      return "Layer";
    }

    if (name.size() > ParticleLayer::maxNameLength)
    {
      name.resize(ParticleLayer::maxNameLength);
      context.warn("name", "too long, truncated");
    }

    return name;
  }

  std::optional<uuids::uuid> readTexture(const json& object, const Context& context)
  {
    if (!object.contains("texture") || object.at("texture").is_null())
    {
      return std::nullopt;
    }

    const auto& value = object.at("texture");
    if (value.is_string())
    {
      const auto text = value.get<std::string>();
      if (text.empty())
      {
        return std::nullopt;
      }

      if (const auto parsed = uuids::uuid::from_string(text))
      {
        return parsed;
      }
    }

    context.warn("texture", "not a valid uuid, using none");
    return std::nullopt;
  }

  ParticleLayer readLayer(const json& object, const Context& context)
  {
    using Layer = ParticleLayer;

    const Layer defaults;
    Layer layer;
    layer.name = readName(object, context);
    layer.maxParticles = readCount(object, "maxParticles", defaults.maxParticles, 1,
                                   ParticleEffect::maxParticlesPerLayer, context, "maxParticles");
    layer.duration = readFloat(object, "duration", defaults.duration, Layer::minDuration, Layer::maxDuration,
                               context, "duration");
    layer.looping = readBool(object, "looping", defaults.looping, context);
    layer.prewarm = readBool(object, "prewarm", defaults.prewarm, context);
    layer.rate = readFloat(object, "rate", defaults.rate, 0.0f, Layer::maxRate, context, "rate");
    layer.bursts = readBursts(object, layer.duration, context);
    layer.shape = readEnum(object, "shape", defaults.shape, {"point", "sphere", "cone", "box"}, context);
    layer.radius = readFloat(object, "radius", defaults.radius, 0.0f, Layer::maxRadius, context, "radius");
    layer.angle = readFloat(object, "angle", defaults.angle, 0.0f, Layer::maxAngle, context, "angle");
    layer.boxExtents = readVec3(object, "boxExtents", defaults.boxExtents, 0.0f, Layer::maxExtent, context);
    layer.emitFromSurface = readBool(object, "emitFromSurface", defaults.emitFromSurface, context);
    layer.randomDirection = readBool(object, "randomDirection", defaults.randomDirection, context);
    layer.lifetime = readRange(object, "lifetime", defaults.lifetime, Layer::minLifetime, Layer::maxLifetime, context);
    layer.speed = readRange(object, "speed", defaults.speed, -Layer::maxSpeed, Layer::maxSpeed, context);
    layer.size = readRange(object, "size", defaults.size, 0.0f, Layer::maxSize, context);
    layer.rotation = readRange(object, "rotation", defaults.rotation, -Layer::maxRotation, Layer::maxRotation, context);
    layer.angularVelocity = readRange(object, "angularVelocity", defaults.angularVelocity,
                                      -Layer::maxAngularVelocity, Layer::maxAngularVelocity, context);
    layer.colorOverLife = readColorKeys(object, context);
    layer.sizeOverLife = readCurve(object, "sizeOverLife", context);
    layer.speedOverLife = readCurve(object, "speedOverLife", context);
    layer.gravity = readFloat(object, "gravity", defaults.gravity, -Layer::maxForce, Layer::maxForce, context,
                              "gravity");
    layer.drag = readFloat(object, "drag", defaults.drag, 0.0f, Layer::maxDrag, context, "drag");
    layer.constantForce = readVec3(object, "constantForce", defaults.constantForce, -Layer::maxForce,
                                   Layer::maxForce, context);
    layer.noiseStrength = readFloat(object, "noiseStrength", defaults.noiseStrength, 0.0f, Layer::maxNoiseStrength,
                                    context, "noiseStrength");
    layer.noiseFrequency = readFloat(object, "noiseFrequency", defaults.noiseFrequency, Layer::minNoiseFrequency,
                                     Layer::maxNoiseFrequency, context, "noiseFrequency");
    layer.texture = readTexture(object, context);
    layer.flipbookColumns = readCount(object, "flipbookColumns", defaults.flipbookColumns, 1,
                                      Layer::maxFlipbookCells, context, "flipbookColumns");
    layer.flipbookRows = readCount(object, "flipbookRows", defaults.flipbookRows, 1, Layer::maxFlipbookCells,
                                   context, "flipbookRows");
    layer.flipbookFps = readFloat(object, "flipbookFps", defaults.flipbookFps, 0.0f, Layer::maxFlipbookFps,
                                  context, "flipbookFps");
    layer.blend = readEnum(object, "blend", defaults.blend, {"alpha", "additive"}, context);
    layer.facing = readEnum(object, "facing", defaults.facing, {"camera", "velocity", "horizontal"}, context);
    layer.space = readEnum(object, "space", defaults.space, {"world", "local"}, context);

    return layer;
  }

  json rangeToJSON(const ParticleRange& range)
  {
    return {{"min", range.min}, {"max", range.max}};
  }

  json vec3ToJSON(const glm::vec3& value)
  {
    return json::array({value.x, value.y, value.z});
  }

  json curveToJSON(const std::vector<ParticleCurveKey>& keys)
  {
    auto result = json::array();
    for (const auto& key : keys)
    {
      result.push_back({{"t", key.t}, {"value", key.value}});
    }

    return result;
  }

  json layerToJSON(const ParticleLayer& layer)
  {
    auto bursts = json::array();
    for (const auto& burst : layer.bursts)
    {
      bursts.push_back({{"time", burst.time}, {"count", burst.count}});
    }

    auto colors = json::array();
    for (const auto& key : layer.colorOverLife)
    {
      colors.push_back({{"t", key.t}, {"color", json::array({key.color.r, key.color.g, key.color.b, key.color.a})}});
    }

    constexpr std::array<const char*, 4> shapes = {"point", "sphere", "cone", "box"};
    constexpr std::array<const char*, 2> blends = {"alpha", "additive"};
    constexpr std::array<const char*, 3> facings = {"camera", "velocity", "horizontal"};
    constexpr std::array<const char*, 2> spaces = {"world", "local"};

    json result = {
      {"name", layer.name},
      {"maxParticles", layer.maxParticles},
      {"duration", layer.duration},
      {"looping", layer.looping},
      {"prewarm", layer.prewarm},
      {"rate", layer.rate},
      {"bursts", bursts},
      {"shape", shapes.at(static_cast<size_t>(layer.shape))},
      {"radius", layer.radius},
      {"angle", layer.angle},
      {"boxExtents", vec3ToJSON(layer.boxExtents)},
      {"emitFromSurface", layer.emitFromSurface},
      {"randomDirection", layer.randomDirection},
      {"lifetime", rangeToJSON(layer.lifetime)},
      {"speed", rangeToJSON(layer.speed)},
      {"size", rangeToJSON(layer.size)},
      {"rotation", rangeToJSON(layer.rotation)},
      {"angularVelocity", rangeToJSON(layer.angularVelocity)},
      {"colorOverLife", colors},
      {"sizeOverLife", curveToJSON(layer.sizeOverLife)},
      {"speedOverLife", curveToJSON(layer.speedOverLife)},
      {"gravity", layer.gravity},
      {"drag", layer.drag},
      {"constantForce", vec3ToJSON(layer.constantForce)},
      {"noiseStrength", layer.noiseStrength},
      {"noiseFrequency", layer.noiseFrequency},
      {"flipbookColumns", layer.flipbookColumns},
      {"flipbookRows", layer.flipbookRows},
      {"flipbookFps", layer.flipbookFps},
      {"blend", blends.at(static_cast<size_t>(layer.blend))},
      {"facing", facings.at(static_cast<size_t>(layer.facing))},
      {"space", spaces.at(static_cast<size_t>(layer.space))}
    };

    if (layer.texture)
    {
      result["texture"] = uuids::to_string(*layer.texture);
    }

    return result;
  }

  void readVersion(const json& body, const Context& context)
  {
    if (!body.contains("version"))
    {
      return;
    }

    const auto& version = body.at("version");
    if (!version.is_number())
    {
      context.warn("version", "not a number");
    }
    else if (version.get<double>() > effectVersion)
    {
      context.warn("version", "newer than this build understands, loading what is known");
    }
  }
}

std::optional<float> ParticleEffect::finiteDuration() const
{
  float total = 0.0f;
  for (const auto& layer : layers)
  {
    if (layer.looping)
    {
      return std::nullopt;
    }

    float end = 0.0f;
    if (layer.rate > 0.0f)
    {
      end = layer.duration;
    }
    else if (!layer.bursts.empty())
    {
      for (const auto& burst : layer.bursts)
      {
        end = std::max(end, burst.time);
      }
    }
    else
    {
      continue;
    }

    total = std::max(total, end + layer.lifetime.max);
  }

  return total;
}

json ParticleEffect::serialize() const
{
  auto serializedLayers = json::array();
  for (const auto& layer : layers)
  {
    serializedLayers.push_back(layerToJSON(layer));
  }

  return {{"version", effectVersion}, {"layers", serializedLayers}};
}

std::optional<ParticleEffect> ParticleEffect::loadFromJSON(const json& body, std::vector<std::string>* warnings)
{
  if (!body.is_object() || !body.contains("layers") || !body.at("layers").is_array())
  {
    return std::nullopt;
  }

  readVersion(body, {warnings, ""});

  const auto& entries = body.at("layers");
  if (entries.size() > maxLayers)
  {
    Context{warnings, ""}.warn("layers", "too many layers, extra ones dropped");
  }

  ParticleEffect effect;
  for (size_t i = 0; i < entries.size() && effect.layers.size() < maxLayers; ++i)
  {
    const Context context{warnings, "layer " + std::to_string(i) + " "};
    if (!entries.at(i).is_object())
    {
      context.warn("entry", "not an object, dropped");
      continue;
    }

    effect.layers.push_back(readLayer(entries.at(i), context));
  }

  if (effect.layers.empty())
  {
    return std::nullopt;
  }

  return effect;
}
