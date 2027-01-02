#include "BlendSpaceCodec.h"
#include "JsonBody.h"
#include <nlohmann/json.hpp>
#include <utility>

using json = nlohmann::json;
using jsonBody::hasVersion;
using jsonBody::member;
using jsonBody::readFloat;
using jsonBody::readString;
using jsonBody::refuse;

namespace {
  constexpr int formatVersion = 1;

  bool readUuid(const json* value, uuids::uuid& out)
  {
    std::string text;
    if (!readString(value, text))
    {
      return false;
    }

    const auto uuid = uuids::uuid::from_string(text);
    if (!uuid)
    {
      return false;
    }

    out = *uuid;
    return true;
  }
}

json blendSpaceToJSON(const BlendSpace& space)
{
  json entries = json::array();
  for (const auto& [clip, value] : space.entries)
  {
    entries.push_back({{"clip", uuids::to_string(clip)}, {"value", value}});
  }

  return {{"version", formatVersion}, {"skeleton", uuids::to_string(space.skeleton)}, {"entries", std::move(entries)}};
}

std::optional<BlendSpace> blendSpaceFromJSON(const json& body, std::string* problem)
{
  const json* entries = member(body, "entries");
  if (!hasVersion(body, formatVersion) || !entries || !entries->is_array())
  {
    return refuse(problem, "not a version " + std::to_string(formatVersion) + " blend space");
  }

  BlendSpace space;
  if (!readUuid(member(body, "skeleton"), space.skeleton))
  {
    return refuse(problem, "its body names no skeleton");
  }

  for (const auto& entry : *entries)
  {
    auto& [clip, value] = space.entries.emplace_back();
    if (!readUuid(member(entry, "clip"), clip) || !readFloat(member(entry, "value"), value))
    {
      return refuse(problem, "entry " + std::to_string(space.entries.size() - 1) + " has a missing or unusable value");
    }
  }

  if (auto found = blendSpaceProblem(space))
  {
    return refuse(problem, std::move(*found));
  }

  return space;
}
