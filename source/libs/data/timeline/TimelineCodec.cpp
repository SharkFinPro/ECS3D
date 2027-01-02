#include "TimelineCodec.h"
#include <nlohmann/json.hpp>
#include <array>
#include <cmath>
#include <cstddef>
#include <limits>
#include <type_traits>
#include <utility>

using json = nlohmann::json;

namespace {
  // Indexed by TimelineEase.
  constexpr std::array<const char*, 3> easeNames{ "step", "linear", "smooth" };

  json uuidToJSON(const uuids::uuid& uuid)
  {
    return uuid.is_nil() ? std::string{} : uuids::to_string(uuid);
  }

  json valueToJSON(const TimelineValue& value)
  {
    return std::visit([]<typename Value>(const Value& held) -> json
    {
      if constexpr (std::is_same_v<Value, float> || std::is_same_v<Value, bool> || std::is_same_v<Value, std::string>)
      {
        return held;
      }
      else
      {
        json components = json::array();
        for (glm::length_t i = 0; i < Value::length(); ++i)
        {
          components.push_back(held[i]);
        }
        return components;
      }
    }, value);
  }

  json keyToJSON(const TimelineKey& key)
  {
    return {{"time", key.time}, {"value", valueToJSON(key.value)},
            {"ease", easeNames[static_cast<std::size_t>(key.ease)]}};
  }

  json keyToJSON(const CameraKey& key)
  {
    return {{"time", key.time}, {"object", uuidToJSON(key.object)}};
  }

  json keyToJSON(const SoundKey& key)
  {
    return {{"time", key.time}, {"clip", uuidToJSON(key.clip)}, {"volume", key.volume}};
  }

  json keyToJSON(const EventKey& key)
  {
    return {{"time", key.time}, {"name", key.name}};
  }

  template <typename Key>
  json keysToJSON(const std::vector<Key>& keys)
  {
    json entries = json::array();
    for (const auto& key : keys)
    {
      entries.push_back(keyToJSON(key));
    }
    return entries;
  }

  json trackToJSON(const FieldTrack& track)
  {
    return {{"kind", "field"}, {"object", uuidToJSON(track.object)}, {"component", track.component},
            {"field", track.field}, {"keys", keysToJSON(track.keys)}};
  }

  json trackToJSON(const CameraTrack& track)
  {
    return {{"kind", "camera"}, {"keys", keysToJSON(track.keys)}};
  }

  json trackToJSON(const SoundTrack& track)
  {
    return {{"kind", "sound"}, {"object", uuidToJSON(track.object)}, {"keys", keysToJSON(track.keys)}};
  }

  json trackToJSON(const EventTrack& track)
  {
    return {{"kind", "event"}, {"keys", keysToJSON(track.keys)}};
  }

  // Null when object is not an object or lacks the key.
  const json* member(const json& object, const char* key)
  {
    if (!object.is_object())
    {
      return nullptr;
    }

    const auto found = object.find(key);
    return found == object.end() ? nullptr : &*found;
  }

  bool readFloat(const json* value, float& out)
  {
    // Bounded as a double: narrowing a number outside the float range is undefined.
    if (!value || !value->is_number() ||
        !(std::abs(value->get<double>()) <= std::numeric_limits<float>::max()))
    {
      return false;
    }

    out = value->get<float>();
    return true;
  }

  bool readString(const json* value, std::string& out)
  {
    if (!value || !value->is_string())
    {
      return false;
    }

    out = value->get<std::string>();
    return true;
  }

  // Empty text is the nil uuid.
  bool readUuid(const json* value, uuids::uuid& out)
  {
    std::string text;
    if (!readString(value, text))
    {
      return false;
    }

    if (text.empty())
    {
      out = uuids::uuid{};
      return true;
    }

    const auto uuid = uuids::uuid::from_string(text);
    out = uuid.value_or(uuids::uuid{});
    return uuid.has_value();
  }

  // A track's object may be left out, which means the owner.
  bool readTrackObject(const json& track, uuids::uuid& out)
  {
    const json* value = member(track, "object");
    return !value || readUuid(value, out);
  }

  template <typename Vector>
  bool readVector(const json& value, TimelineValue& out)
  {
    Vector vector{};
    for (glm::length_t i = 0; i < Vector::length(); ++i)
    {
      if (!readFloat(&value[static_cast<std::size_t>(i)], vector[i]))
      {
        return false;
      }
    }

    out = vector;
    return true;
  }

  bool readArrayValue(const json& value, TimelineValue& out)
  {
    switch (value.size())
    {
      case 2:
        return readVector<glm::vec2>(value, out);
      case 3:
        return readVector<glm::vec3>(value, out);
      case 4:
        return readVector<glm::vec4>(value, out);
      default:
        return false;
    }
  }

  bool readValue(const json* value, TimelineValue& out)
  {
    if (!value)
    {
      return false;
    }

    if (value->is_boolean())
    {
      out = value->get<bool>();
      return true;
    }

    if (value->is_string())
    {
      out = value->get<std::string>();
      return true;
    }

    if (value->is_array())
    {
      return readArrayValue(*value, out);
    }

    float number = 0.0f;
    const bool read = readFloat(value, number);
    out = number;
    return read;
  }

  bool readEase(const json* value, TimelineEase& out)
  {
    if (!value)
    {
      out = TimelineEase::linear;
      return true;
    }

    for (std::size_t i = 0; i < easeNames.size(); ++i)
    {
      if (*value == easeNames[i])
      {
        out = static_cast<TimelineEase>(i);
        return true;
      }
    }

    return false;
  }

  // Each reads what a key holds besides its time, and returns why it could not.
  std::optional<std::string> readKey(const json& entry, TimelineKey& key)
  {
    if (!readValue(member(entry, "value"), key.value))
    {
      return "value is not a number, 2 to 4 numbers, a bool or a string";
    }

    if (!readEase(member(entry, "ease"), key.ease))
    {
      return "unknown ease";
    }

    return std::nullopt;
  }

  std::optional<std::string> readKey(const json& entry, CameraKey& key)
  {
    if (!readUuid(member(entry, "object"), key.object))
    {
      return "object is not a uuid";
    }

    return std::nullopt;
  }

  std::optional<std::string> readKey(const json& entry, SoundKey& key)
  {
    if (!readUuid(member(entry, "clip"), key.clip))
    {
      return "clip is not a uuid";
    }

    const json* volume = member(entry, "volume");
    if (volume && !readFloat(volume, key.volume))
    {
      return "volume is not a number";
    }

    return std::nullopt;
  }

  std::optional<std::string> readKey(const json& entry, EventKey& key)
  {
    if (!readString(member(entry, "name"), key.name))
    {
      return "name is not a string";
    }

    return std::nullopt;
  }

  // The result continues "track N", as do those of the track readers.
  template <typename Key>
  std::optional<std::string> readKeys(const json& track, std::vector<Key>& keys)
  {
    const json* entries = member(track, "keys");
    if (!entries || !entries->is_array())
    {
      return ": keys is not an array";
    }

    // Counted first, so an oversized list is never built.
    if (entries->size() > TimelineClip::maxKeysPerTrack)
    {
      return ": more than " + std::to_string(TimelineClip::maxKeysPerTrack) + " keys";
    }

    for (const auto& entry : *entries)
    {
      Key& key = keys.emplace_back();
      std::optional<std::string> problem = "time is not a number";
      if (readFloat(member(entry, "time"), key.time))
      {
        problem = readKey(entry, key);
      }
      if (problem)
      {
        return ", key " + std::to_string(keys.size() - 1) + ": " + *problem;
      }
    }

    return std::nullopt;
  }

  std::optional<std::string> readTrack(const json& body, FieldTrack& track)
  {
    if (!readTrackObject(body, track.object))
    {
      return ": object is not a uuid";
    }

    if (!readString(member(body, "component"), track.component) || !readString(member(body, "field"), track.field))
    {
      return ": component or field is not a string";
    }

    return readKeys(body, track.keys);
  }

  std::optional<std::string> readTrack(const json& body, CameraTrack& track)
  {
    return readKeys(body, track.keys);
  }

  std::optional<std::string> readTrack(const json& body, SoundTrack& track)
  {
    if (!readTrackObject(body, track.object))
    {
      return ": object is not a uuid";
    }

    return readKeys(body, track.keys);
  }

  std::optional<std::string> readTrack(const json& body, EventTrack& track)
  {
    return readKeys(body, track.keys);
  }

  template <typename Track>
  std::optional<std::string> readTrackAs(const json& body, TimelineTrack& track)
  {
    return readTrack(body, track.emplace<Track>());
  }

  std::optional<std::string> readAnyTrack(const json& body, TimelineTrack& track)
  {
    std::string kind;
    if (!readString(member(body, "kind"), kind))
    {
      return ": kind is not a string";
    }

    if (kind == "field")
    {
      return readTrackAs<FieldTrack>(body, track);
    }
    if (kind == "camera")
    {
      return readTrackAs<CameraTrack>(body, track);
    }
    if (kind == "sound")
    {
      return readTrackAs<SoundTrack>(body, track);
    }
    if (kind == "event")
    {
      return readTrackAs<EventTrack>(body, track);
    }

    return ": unknown kind";
  }

  std::nullopt_t refuse(std::string* problem, std::string why)
  {
    if (problem)
    {
      *problem = std::move(why);
    }

    return std::nullopt;
  }
}

json timelineToJSON(const TimelineClip& clip)
{
  json tracks = json::array();
  for (const auto& track : clip.tracks)
  {
    tracks.push_back(std::visit([](const auto& held) { return trackToJSON(held); }, track));
  }

  return {{"duration", clip.duration}, {"tracks", std::move(tracks)}};
}

std::optional<TimelineClip> timelineFromJSON(const json& body, std::string* problem)
{
  TimelineClip clip;
  if (!readFloat(member(body, "duration"), clip.duration))
  {
    return refuse(problem, "duration is not a number");
  }

  const json* tracks = member(body, "tracks");
  if (!tracks || !tracks->is_array())
  {
    return refuse(problem, "tracks is not an array");
  }

  if (tracks->size() > TimelineClip::maxTracks)
  {
    return refuse(problem, "more than " + std::to_string(TimelineClip::maxTracks) + " tracks");
  }

  for (const auto& entry : *tracks)
  {
    if (const auto why = readAnyTrack(entry, clip.tracks.emplace_back()))
    {
      return refuse(problem, "track " + std::to_string(clip.tracks.size() - 1) + *why);
    }
  }

  if (auto found = timelineProblem(clip))
  {
    return refuse(problem, std::move(*found));
  }

  return clip;
}
