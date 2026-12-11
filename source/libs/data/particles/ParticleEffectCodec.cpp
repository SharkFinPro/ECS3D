#include "ParticleEffectCodec.h"

#include <nlohmann/json.hpp>
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <initializer_list>
#include <limits>
#include <optional>
#include <string_view>
#include <utility>

namespace {
  using json = nlohmann::json;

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
  // The comparison happens in float so a hand-written 0.05 does not warn against the float bound 0.05f.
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

    constexpr double floatLimit = std::numeric_limits<float>::max();
    const auto asFloat = static_cast<float>(std::clamp(number, -floatLimit, floatLimit));
    const float clamped = std::clamp(asFloat, static_cast<float>(lo), static_cast<float>(hi));
    if (clamped != asFloat)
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
    if (object.contains(key) && object.at(key).is_number())
    {
      const double raw = object.at(key).get<double>();
      if (std::isfinite(raw) && raw != std::floor(raw))
      {
        context.warn(field, "not a whole number, truncated");
      }
    }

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

  // The limit is in bytes; cut back to a code point boundary so the name stays valid UTF-8.
  std::string truncateUtf8(std::string name, const size_t maxBytes)
  {
    size_t cut = maxBytes;
    while (cut > 0 && (static_cast<unsigned char>(name[cut]) & 0xC0) == 0x80)
    {
      --cut;
    }

    name.resize(cut);
    return name;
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
      name = truncateUtf8(std::move(name), ParticleLayer::maxNameLength);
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
        if (!parsed->is_nil())
        {
          return parsed;
        }

        context.warn("texture", "nil uuid, using none");
        return std::nullopt;
      }
    }

    context.warn("texture", "not a valid uuid, using none");
    return std::nullopt;
  }

  void readEmissionFields(const json& object, ParticleLayer& layer, const Context& context)
  {
    const ParticleLayer defaults;
    layer.name = readName(object, context);
    layer.maxParticles = readCount(object, "maxParticles", defaults.maxParticles, 1,
                                   ParticleEffect::maxParticlesPerLayer, context, "maxParticles");
    layer.duration = readFloat(object, "duration", defaults.duration, ParticleLayer::minDuration,
                               ParticleLayer::maxDuration, context, "duration");
    layer.looping = readBool(object, "looping", defaults.looping, context);
    layer.prewarm = readBool(object, "prewarm", defaults.prewarm, context);
    layer.rate = readFloat(object, "rate", defaults.rate, 0.0f, ParticleLayer::maxRate, context, "rate");
    layer.bursts = readBursts(object, layer.duration, context);
  }

  void readShapeFields(const json& object, ParticleLayer& layer, const Context& context)
  {
    const ParticleLayer defaults;
    layer.shape = readEnum(object, "shape", defaults.shape, {"point", "sphere", "cone", "box"}, context);
    layer.radius = readFloat(object, "radius", defaults.radius, 0.0f, ParticleLayer::maxRadius, context, "radius");
    layer.angle = readFloat(object, "angle", defaults.angle, 0.0f, ParticleLayer::maxAngle, context, "angle");
    layer.boxExtents = readVec3(object, "boxExtents", defaults.boxExtents, 0.0f, ParticleLayer::maxExtent, context);
    layer.emitFromSurface = readBool(object, "emitFromSurface", defaults.emitFromSurface, context);
    layer.randomDirection = readBool(object, "randomDirection", defaults.randomDirection, context);
  }

  void readMotionFields(const json& object, ParticleLayer& layer, const Context& context)
  {
    using Layer = ParticleLayer;

    const Layer defaults;
    layer.lifetime = readRange(object, "lifetime", defaults.lifetime, Layer::minLifetime, Layer::maxLifetime, context);
    layer.speed = readRange(object, "speed", defaults.speed, -Layer::maxSpeed, Layer::maxSpeed, context);
    layer.size = readRange(object, "size", defaults.size, 0.0f, Layer::maxSize, context);
    layer.rotation = readRange(object, "rotation", defaults.rotation, -Layer::maxRotation, Layer::maxRotation, context);
    layer.angularVelocity = readRange(object, "angularVelocity", defaults.angularVelocity,
                                      -Layer::maxAngularVelocity, Layer::maxAngularVelocity, context);
    layer.colorOverLife = readColorKeys(object, context);
    layer.sizeOverLife = readCurve(object, "sizeOverLife", context);
    layer.speedOverLife = readCurve(object, "speedOverLife", context);
  }

  void readForceFields(const json& object, ParticleLayer& layer, const Context& context)
  {
    using Layer = ParticleLayer;

    const Layer defaults;
    layer.gravity = readFloat(object, "gravity", defaults.gravity, -Layer::maxForce, Layer::maxForce, context,
                              "gravity");
    layer.drag = readFloat(object, "drag", defaults.drag, 0.0f, Layer::maxDrag, context, "drag");
    layer.constantForce = readVec3(object, "constantForce", defaults.constantForce, -Layer::maxForce,
                                   Layer::maxForce, context);
    layer.noiseStrength = readFloat(object, "noiseStrength", defaults.noiseStrength, 0.0f, Layer::maxNoiseStrength,
                                    context, "noiseStrength");
    layer.noiseFrequency = readFloat(object, "noiseFrequency", defaults.noiseFrequency, Layer::minNoiseFrequency,
                                     Layer::maxNoiseFrequency, context, "noiseFrequency");
  }

  void readLookFields(const json& object, ParticleLayer& layer, const Context& context)
  {
    using Layer = ParticleLayer;

    const Layer defaults;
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
  }
}

namespace particlecodec {
  ParticleLayer readLayer(const json& object, std::vector<std::string>* warnings, const std::string& prefix)
  {
    const Context context{warnings, prefix};
    ParticleLayer layer;
    readEmissionFields(object, layer, context);
    readShapeFields(object, layer, context);
    readMotionFields(object, layer, context);
    readForceFields(object, layer, context);
    readLookFields(object, layer, context);
    return layer;
  }

  void readVersion(const json& body, std::vector<std::string>* warnings)
  {
    if (!body.contains("version"))
    {
      return;
    }

    const Context context{warnings, ""};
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
