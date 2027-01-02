#ifndef RAGDOLLCODEC_H
#define RAGDOLLCODEC_H

#include "Ragdoll.h"
#include <nlohmann/json_fwd.hpp>
#include <optional>
#include <string>

[[nodiscard]] nlohmann::json ragdollToJSON(const RagdollDefinition& definition);

// Nothing when the body is malformed; problem, when given, then says why. Keys the reader does not know are ignored.
[[nodiscard]] std::optional<RagdollDefinition> ragdollFromJSON(const nlohmann::json& body,
                                                               std::string* problem = nullptr);

#endif //RAGDOLLCODEC_H
