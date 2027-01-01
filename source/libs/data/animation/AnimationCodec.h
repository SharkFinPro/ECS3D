#ifndef ANIMATIONCODEC_H
#define ANIMATIONCODEC_H

#include "AnimationClip.h"
#include "Skeleton.h"
#include <nlohmann/json_fwd.hpp>
#include <optional>
#include <string>

[[nodiscard]] nlohmann::json skeletonToJSON(const Skeleton& skeleton);

[[nodiscard]] nlohmann::json clipToJSON(const AnimationClip& clip);

// Nothing when the body is malformed; problem, when given, then says why. Keys the reader does not know are ignored.
[[nodiscard]] std::optional<Skeleton> skeletonFromJSON(const nlohmann::json& body, std::string* problem = nullptr);

[[nodiscard]] std::optional<AnimationClip> clipFromJSON(const nlohmann::json& body, std::string* problem = nullptr);

#endif //ANIMATIONCODEC_H
