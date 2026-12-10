#ifndef PARTICLEEFFECTCODEC_H
#define PARTICLEEFFECTCODEC_H

#include "ParticleEffect.h"

#include <nlohmann/json_fwd.hpp>
#include <string>
#include <vector>

// Internal JSON reading and writing for ParticleEffect; use ParticleEffect::serialize and loadFromJSON instead.
namespace particlecodec {
  constexpr int effectVersion = 1;

  // Reads one layer, clamping every field; each warning is prefixed with `prefix`. warnings may be null.
  [[nodiscard]] ParticleLayer readLayer(const nlohmann::json& object, std::vector<std::string>* warnings,
                                        const std::string& prefix);

  void readVersion(const nlohmann::json& body, std::vector<std::string>* warnings);

  [[nodiscard]] nlohmann::json layerToJSON(const ParticleLayer& layer);
}

#endif //PARTICLEEFFECTCODEC_H
