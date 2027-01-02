#include <gtest/gtest.h>

#include "timeline/TimelineCodec.h"

#include <nlohmann/json.hpp>
#include <glm/vec2.hpp>
#include <glm/vec3.hpp>
#include <glm/vec4.hpp>
#include <limits>
#include <optional>
#include <string>
#include <variant>
#include <vector>

using json = nlohmann::json;

namespace {
  constexpr const char* cameraId = "11111111-2222-3333-4444-555555555555";
  constexpr const char* soundId = "66666666-7777-8888-9999-aaaaaaaaaaaa";

  uuids::uuid idFrom(const char* text)
  {
    return *uuids::uuid::from_string(text);
  }

  FieldTrack fieldTrack(const char* field, const TimelineValue& first, const TimelineValue& second)
  {
    return { .object = idFrom(cameraId), .component = "LightRenderer", .field = field,
             .keys = { { .time = 0.1f, .value = first, .ease = TimelineEase::step },
                       { .time = 1.7f, .value = second, .ease = TimelineEase::smooth } } };
  }

  TimelineClip sampleClip()
  {
    TimelineClip clip;
    clip.duration = 2.3f;
    clip.tracks = {
      fieldTrack("number", 0.2f, -1000.7f),
      fieldTrack("two", glm::vec2(0.1f, 0.2f), glm::vec2(0.3f)),
      fieldTrack("three", glm::vec3(0.1f, 0.2f, 0.3f), glm::vec3(1.0f / 3.0f)),
      fieldTrack("four", glm::vec4(0.1f, 0.2f, 0.3f, 0.4f), glm::vec4(1.0f)),
      fieldTrack("flag", true, false),
      fieldTrack("word", std::string("a"), std::string()),
      CameraTrack{ .keys = { { .time = 0.0f, .object = idFrom(cameraId) } } },
      SoundTrack{ .object = {}, .keys = { { .time = 1.0f, .clip = idFrom(soundId), .volume = 0.7f } } },
      EventTrack{ .keys = { { .time = 2.3f, .name = "doorOpen" } } }
    };
    return clip;
  }

  // One track of each kind, small enough to address by path.
  json validBody()
  {
    return json::parse(std::string(R"({ "duration": 5, "tracks": [
      { "kind": "field", "object": "", "component": "Box", "field": "size",
        "keys": [ { "time": 0, "value": [1, 2, 3], "ease": "linear" } ] },
      { "kind": "camera", "keys": [ { "time": 0, "object": ")") + cameraId + R"(" } ] },
      { "kind": "sound", "object": "", "keys": [ { "time": 1, "clip": ")" + soundId + R"(", "volume": 1 } ] },
      { "kind": "event", "keys": [ { "time": 2, "name": "doorOpen" } ] } ] })");
  }

  // One change to a valid body: the value at path is replaced, or erased when there is none.
  struct Breakage {
    const char* path;
    std::optional<json> value;
    const char* problem;
  };

  void expectRefused(const Breakage& breakage)
  {
    json body = validBody();
    const json::json_pointer path(breakage.path);
    if (breakage.value)
    {
      body[path] = *breakage.value;
    }
    else
    {
      body.at(path.parent_pointer()).erase(path.back());
    }

    std::string problem;
    EXPECT_FALSE(timelineFromJSON(body, &problem).has_value()) << breakage.path;
    EXPECT_EQ(problem.find(breakage.problem), 0u) << breakage.path << " gave: " << problem;
    EXPECT_FALSE(timelineFromJSON(body).has_value()) << breakage.path;
  }
}

TEST(TimelineCodecTest, EveryKindOfTrackRoundTripsExactly)
{
  const json written = timelineToJSON(sampleClip());

  std::string problem;
  const auto read = timelineFromJSON(json::parse(written.dump()), &problem);
  ASSERT_TRUE(read.has_value()) << problem;

  const TimelineClip original = sampleClip();
  EXPECT_EQ(read->duration, original.duration);
  ASSERT_EQ(read->tracks.size(), original.tracks.size());
  for (std::size_t i = 0; i < original.tracks.size(); ++i)
  {
    ASSERT_EQ(read->tracks[i].index(), original.tracks[i].index());
  }

  for (std::size_t i = 0; i < 6; ++i)
  {
    const auto& before = std::get<FieldTrack>(original.tracks[i]);
    const auto& after = std::get<FieldTrack>(read->tracks[i]);
    EXPECT_EQ(after.object, before.object);
    EXPECT_EQ(after.component, before.component);
    EXPECT_EQ(after.field, before.field);
    ASSERT_EQ(after.keys.size(), before.keys.size());
    for (std::size_t k = 0; k < before.keys.size(); ++k)
    {
      EXPECT_EQ(after.keys[k].time, before.keys[k].time);
      EXPECT_EQ(after.keys[k].value, before.keys[k].value) << before.field;
      EXPECT_EQ(after.keys[k].ease, before.keys[k].ease);
    }
  }

  const auto& camera = std::get<CameraTrack>(read->tracks[6]);
  EXPECT_EQ(camera.keys.at(0).object, idFrom(cameraId));
  const auto& sound = std::get<SoundTrack>(read->tracks[7]);
  EXPECT_TRUE(sound.object.is_nil());
  EXPECT_EQ(sound.keys.at(0).clip, idFrom(soundId));
  EXPECT_EQ(sound.keys.at(0).volume, 0.7f);
  EXPECT_EQ(std::get<EventTrack>(read->tracks[8]).keys.at(0).name, "doorOpen");

  EXPECT_EQ(timelineToJSON(*read), written);
}

TEST(TimelineCodecTest, TheJsonHasTheDocumentedShape)
{
  const json written = timelineToJSON(sampleClip());

  EXPECT_EQ(written.at("tracks").at(0).at("kind"), "field");
  EXPECT_EQ(written.at("tracks").at(0).at("keys").at(0).at("ease"), "step");
  EXPECT_EQ(written.at("tracks").at(2).at("keys").at(0).at("value").size(), 3u);
  EXPECT_EQ(written.at("tracks").at(6).at("kind"), "camera");
  EXPECT_EQ(written.at("tracks").at(7).at("object"), "");
  EXPECT_EQ(written.at("tracks").at(8).at("kind"), "event");
}

TEST(TimelineCodecTest, OptionalKeysDefaultAndUnknownOnesAreIgnored)
{
  json body = validBody();
  body["later"] = 1;
  body["tracks"][0]["later"] = 1;
  body["tracks"][0]["keys"][0]["later"] = 1;
  body["tracks"][0].erase("object");
  body["tracks"][0]["keys"][0].erase("ease");
  body["tracks"][2].erase("object");
  body["tracks"][2]["keys"][0].erase("volume");

  std::string problem;
  const auto read = timelineFromJSON(body, &problem);
  ASSERT_TRUE(read.has_value()) << problem;

  const auto& field = std::get<FieldTrack>(read->tracks[0]);
  EXPECT_TRUE(field.object.is_nil());
  EXPECT_EQ(field.keys.at(0).ease, TimelineEase::linear);
  // Integers in the file are floats.
  EXPECT_EQ(field.keys.at(0).value, TimelineValue(glm::vec3(1.0f, 2.0f, 3.0f)));
  EXPECT_EQ(std::get<SoundTrack>(read->tracks[2]).keys.at(0).volume, 1.0f);
}

TEST(TimelineCodecTest, MalformedBodiesAreRefusedAndSayWhere)
{
  ASSERT_TRUE(timelineFromJSON(validBody()).has_value());
  EXPECT_FALSE(timelineFromJSON(json::array()).has_value());

  const std::vector<Breakage> breakages = {
    { "/duration", std::nullopt, "duration is not a number" },
    { "/duration", json("5"), "duration is not a number" },
    { "/duration", json(1e300), "duration is not a number" },
    { "/duration", json(0), "the duration is outside" },
    { "/tracks", std::nullopt, "tracks is not an array" },
    { "/tracks", json::object(), "tracks is not an array" },
    { "/tracks/1", json(3), "track 1: kind is not a string" },
    { "/tracks/1/kind", std::nullopt, "track 1: kind is not a string" },
    { "/tracks/1/kind", json("light"), "track 1: unknown kind" },
    { "/tracks/0/object", json("nope"), "track 0: object is not a uuid" },
    { "/tracks/0/object", json(4), "track 0: object is not a uuid" },
    { "/tracks/2/object", json("nope"), "track 2: object is not a uuid" },
    { "/tracks/0/component", std::nullopt, "track 0: component or field" },
    { "/tracks/0/field", json(1), "track 0: component or field" },
    { "/tracks/0/keys", std::nullopt, "track 0: keys is not an array" },
    { "/tracks/3/keys", json(2), "track 3: keys is not an array" },
    { "/tracks/3/keys/0", json(2), "track 3, key 0: time is not a number" },
    { "/tracks/3/keys/0/time", std::nullopt, "track 3, key 0: time is not a number" },
    { "/tracks/3/keys/0/time", json(true), "track 3, key 0: time is not a number" },
    { "/tracks/3/keys/0/time", json(9), "track 3, key 0: the time is outside" },
    { "/tracks/0/keys/0/value", std::nullopt, "track 0, key 0: value is not" },
    { "/tracks/0/keys/0/value", json(nullptr), "track 0, key 0: value is not" },
    { "/tracks/0/keys/0/value", json::object(), "track 0, key 0: value is not" },
    { "/tracks/0/keys/0/value", json::array({ 1 }), "track 0, key 0: value is not" },
    { "/tracks/0/keys/0/value", json::array({ 1, 2, 3, 4, 5 }), "track 0, key 0: value is not" },
    { "/tracks/0/keys/0/value", json::array({ 1, "2" }), "track 0, key 0: value is not" },
    { "/tracks/0/keys/0/value", json(-1e39), "track 0, key 0: value is not" },
    { "/tracks/0/keys/0/value", json(std::numeric_limits<double>::quiet_NaN()), "track 0, key 0: value is not" },
    { "/tracks/0/keys/0/ease", json("bounce"), "track 0, key 0: unknown ease" },
    { "/tracks/0/keys/0/ease", json(1), "track 0, key 0: unknown ease" },
    { "/tracks/1/keys/0/object", std::nullopt, "track 1, key 0: object is not a uuid" },
    { "/tracks/1/keys/0/object", json(""), "track 1, key 0: no camera object" },
    { "/tracks/2/keys/0/clip", std::nullopt, "track 2, key 0: clip is not a uuid" },
    { "/tracks/2/keys/0/clip", json(""), "track 2, key 0: no sound clip" },
    { "/tracks/2/keys/0/volume", json("1"), "track 2, key 0: volume is not a number" },
    { "/tracks/2/keys/0/volume", json(2), "track 2, key 0: the volume is outside" },
    { "/tracks/3/keys/0/name", std::nullopt, "track 3, key 0: name is not a string" },
    { "/tracks/3/keys/0/name", json(""), "track 3, key 0: the event name is empty" }
  };

  for (const auto& breakage : breakages)
  {
    expectRefused(breakage);
  }
}

TEST(TimelineCodecTest, TheLimitsApplyToAFile)
{
  json body = { { "duration", 5 }, { "tracks", json::array() } };
  for (std::size_t i = 0; i <= TimelineClip::maxTracks; ++i)
  {
    body["tracks"].push_back({ { "kind", "event" }, { "keys", json::array() } });
  }

  std::string problem;
  EXPECT_FALSE(timelineFromJSON(body, &problem).has_value());
  EXPECT_EQ(problem, "more than 256 tracks");

  body["tracks"].erase(0);
  EXPECT_TRUE(timelineFromJSON(body).has_value());
}

TEST(TimelineCodecTest, AnOversizedListIsRefusedBeforeItsEntriesAreRead)
{
  // None of the entries can be read, so only the count can be what is reported.
  const json unreadable = 3;
  std::string problem;

  const json tracks = { { "duration", 5 }, { "tracks", json(TimelineClip::maxTracks + 1, unreadable) } };
  EXPECT_FALSE(timelineFromJSON(tracks, &problem).has_value());
  EXPECT_EQ(problem, "more than 256 tracks");

  const json keys = json(TimelineClip::maxKeysPerTrack + 1, unreadable);
  const json track = { { "kind", "event" }, { "keys", keys } };
  const json body = { { "duration", 5 }, { "tracks", json::array({ track }) } };
  EXPECT_FALSE(timelineFromJSON(body, &problem).has_value());
  EXPECT_EQ(problem, "track 0: more than 4096 keys");
}
