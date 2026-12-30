#ifndef PARTICLEDESCRIPTION_H
#define PARTICLEDESCRIPTION_H

#include <particles/ParticleEffect.h>
#include <VulkanEngine/components/assets/particleSystems/ParticleEmitterDescription.h>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <uuid.h>

namespace vke {
  class Texture2D;
}

// The renderer's description of one effect layer; texture is the layer's resolved sprite (null draws the soft
// sprite). Converts degrees to radians and half box extents to full ones, and clamps whatever the renderer would
// reject, so the result passes vke::findParticleEmitterProblems for any layer ParticleEffect::loadFromJSON produces.
[[nodiscard]] vke::ParticleEmitterDescription describeParticleLayer(const ParticleLayer& layer,
                                                                    std::shared_ptr<vke::Texture2D> texture);

// Scales the spawn rate, the burst counts and the particle capacity by amount (1 or more changes nothing). A burst
// keeps at least one particle and the capacity stays at least one.
void scaleParticleAmount(vke::ParticleEmitterDescription& description, float amount);

// A stable random seed for one layer of one emitter object, so an object looks the same on every run.
[[nodiscard]] uint32_t particleSeed(const uuids::uuid& object, std::size_t layerIndex);

// Seconds of wall time between two particle updates, limited so a hitch or a breakpoint does not fast-forward effects.
[[nodiscard]] float clampParticleFrameDelta(double seconds);

#endif //PARTICLEDESCRIPTION_H
