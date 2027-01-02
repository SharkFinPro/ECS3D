#ifndef BLENDSPACECODEC_H
#define BLENDSPACECODEC_H

#include "BlendSpace.h"
#include <nlohmann/json_fwd.hpp>
#include <optional>
#include <string>

[[nodiscard]] nlohmann::json blendSpaceToJSON(const BlendSpace& space);

// Nothing when the body is malformed; problem, when given, then says why. Keys the reader does not know are ignored.
[[nodiscard]] std::optional<BlendSpace> blendSpaceFromJSON(const nlohmann::json& body, std::string* problem = nullptr);

#endif //BLENDSPACECODEC_H
