#ifndef PARTICLEEFFECT_H
#define PARTICLEEFFECT_H

#include <glm/glm.hpp>
#include <nlohmann/json_fwd.hpp>
#include <uuid.h>
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

struct ParticleRange {
  float min = 1.0f;
  float max = 1.0f;
};

struct ParticleCurveKey {
  float t = 0.0f;
  float value = 1.0f;
};

struct ParticleColorKey {
  float t = 0.0f;
  glm::vec4 color{1.0f};
};

struct ParticleBurst {
  float time = 0.0f;
  uint32_t count = 10;
};

enum class ParticleShape : uint8_t { point, sphere, cone, box };
enum class ParticleBlend : uint8_t { alpha, additive };
enum class ParticleFacing : uint8_t { camera, velocity, horizontal };
enum class ParticleSpace : uint8_t { world, local };

struct ParticleLayer {
  // The clamp bounds loadFromJSON enforces; editor sliders share them.
  static constexpr uint32_t maxNameLength = 64; // bytes, cut on a UTF-8 boundary
  static constexpr float minDuration = 0.05f;
  static constexpr float maxDuration = 3600.0f;
  static constexpr float maxRate = 100000.0f;
  static constexpr uint32_t maxBurstCount = 65536;
  static constexpr float maxRadius = 1000.0f;
  static constexpr float maxAngle = 90.0f;
  static constexpr float maxExtent = 1000.0f;
  static constexpr float minLifetime = 0.01f;
  static constexpr float maxLifetime = 3600.0f;
  static constexpr float maxSpeed = 1000.0f;
  static constexpr float maxSize = 1000.0f;
  static constexpr float maxRotation = 360.0f;
  static constexpr float maxAngularVelocity = 3600.0f;
  static constexpr float maxOverLifeValue = 100.0f;
  static constexpr float maxColorChannel = 100.0f;
  static constexpr float maxForce = 1000.0f;
  static constexpr float maxDrag = 100.0f;
  static constexpr float maxNoiseStrength = 1000.0f;
  static constexpr float minNoiseFrequency = 0.01f;
  static constexpr float maxNoiseFrequency = 100.0f;
  static constexpr uint32_t maxFlipbookCells = 64;
  static constexpr float maxFlipbookFps = 240.0f;

  std::string name = "Layer";
  uint32_t maxParticles = 1000;
  float duration = 2.0f;
  bool looping = true;
  bool prewarm = false;
  float rate = 50.0f;
  std::vector<ParticleBurst> bursts;
  ParticleShape shape = ParticleShape::cone;
  float radius = 0.1f;
  // Cone half angle, in degrees.
  float angle = 25.0f;
  // Half extents, as the box collider has.
  glm::vec3 boxExtents{0.5f};
  bool emitFromSurface = false;
  bool randomDirection = false;
  ParticleRange lifetime{1.0f, 1.5f};
  ParticleRange speed{1.0f, 2.0f};
  ParticleRange size{0.2f, 0.3f};
  // Degrees.
  ParticleRange rotation{0.0f, 0.0f};
  // Degrees per second.
  ParticleRange angularVelocity{0.0f, 0.0f};
  std::vector<ParticleColorKey> colorOverLife;
  std::vector<ParticleCurveKey> sizeOverLife;
  std::vector<ParticleCurveKey> speedOverLife;
  // A multiple of the world's gravity.
  float gravity = 0.0f;
  float drag = 0.0f;
  glm::vec3 constantForce{0.0f};
  float noiseStrength = 0.0f;
  float noiseFrequency = 1.0f;
  std::optional<uuids::uuid> texture;
  uint32_t flipbookColumns = 1;
  uint32_t flipbookRows = 1;
  float flipbookFps = 0.0f;
  ParticleBlend blend = ParticleBlend::alpha;
  ParticleFacing facing = ParticleFacing::camera;
  ParticleSpace space = ParticleSpace::world;
};

struct ParticleEffect {
  static constexpr uint32_t maxLayers = 8;
  static constexpr uint32_t maxParticlesPerLayer = 65536;
  static constexpr uint32_t maxBursts = 8;
  static constexpr uint32_t maxCurveKeys = 8;

  std::vector<ParticleLayer> layers;

  // Seconds until every layer has finished; nullopt when any layer loops.
  [[nodiscard]] std::optional<float> finiteDuration() const;

  [[nodiscard]] nlohmann::json serialize() const;

  // nullopt when the body is not an object with a non-empty "layers" array; warnings may be null.
  [[nodiscard]] static std::optional<ParticleEffect> loadFromJSON(const nlohmann::json& body,
                                                                 std::vector<std::string>* warnings);
};

#endif //PARTICLEEFFECT_H
