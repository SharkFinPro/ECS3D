#ifndef TIMELINECODEC_H
#define TIMELINECODEC_H

#include "TimelineTracks.h"
#include <nlohmann/json_fwd.hpp>
#include <optional>
#include <string>

[[nodiscard]] nlohmann::json timelineToJSON(const TimelineClip& clip);

// Nothing when the body is malformed or timelineProblem refuses it; problem, when given, then says why. Keys the reader
// does not know are ignored.
[[nodiscard]] std::optional<TimelineClip> timelineFromJSON(const nlohmann::json& body, std::string* problem = nullptr);

#endif //TIMELINECODEC_H
