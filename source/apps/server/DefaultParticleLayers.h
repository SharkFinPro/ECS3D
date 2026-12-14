#ifndef DEFAULTPARTICLELAYERS_H
#define DEFAULTPARTICLELAYERS_H

#include <glm/vec3.hpp>
#include <particles/ParticleEffect.h>
#include <string>
#include <vector>

// The built-in project's sample effect layers that use the particle textures, and the helpers every sample layer
// shares. DefaultParticleEffects.cpp combines them with its untextured layers into the effect assets.
namespace defaultproject {

[[nodiscard]] ParticleColorKey colorKey(float t, float r, float g, float b, float a);

[[nodiscard]] std::vector<ParticleColorKey> fadedColor(float r, float g, float b, float peak, float fadeIn = 0.15f,
                                                       float fadeOut = 0.8f);

[[nodiscard]] ParticleLayer torchFlame();
[[nodiscard]] ParticleLayer torchGlints();
[[nodiscard]] ParticleLayer billowingSmoke();
[[nodiscard]] ParticleLayer twinkles(const std::string& name, const glm::vec3& color, float radius, bool surface,
                                     float rate, const ParticleRange& size, const ParticleRange& speed);
[[nodiscard]] ParticleLayer twinkleGlint(float radius, bool surface);
[[nodiscard]] ParticleLayer leaves(const std::string& name, const glm::vec3& color);
[[nodiscard]] ParticleLayer snow();
[[nodiscard]] ParticleLayer risingBubbles();
[[nodiscard]] ParticleLayer shockwaveRing();
[[nodiscard]] ParticleLayer fireball();
[[nodiscard]] ParticleLayer sparkSpray();
[[nodiscard]] ParticleLayer firefliesLayer(const std::string& name, const glm::vec3& color, float rate);

}

#endif
