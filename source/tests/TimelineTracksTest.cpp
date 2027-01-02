#include <gtest/gtest.h>

#include "timeline/TimelineTracks.h"

#include <glm/vec2.hpp>
#include <glm/vec3.hpp>
#include <glm/vec4.hpp>
#include <cmath>
#include <limits>
#include <string>
#include <variant>
#include <vector>

namespace {
  constexpr float tolerance = 1e-5f;
  constexpr float notANumber = std::numeric_limits<float>::quiet_NaN();
  constexpr float infinity = std::numeric_limits<float>::infinity();

  uuids::uuid someId()
  {
    return *uuids::uuid::from_string("11111111-2222-3333-4444-555555555555");
  }

  FieldTrack fieldTrack(std::vector<TimelineKey> keys)
  {
    return { .object = {}, .component = "Transform", .field = "position", .keys = std::move(keys) };
  }

  float sampledNumber(const FieldTrack& track, const float time)
  {
    return std::get<float>(*sampleTrack(track, time));
  }

  std::vector<EventKey> events(const std::vector<float>& times)
  {
    std::vector<EventKey> keys;
    for (const float time : times)
    {
      keys.push_back({ .time = time, .name = "e" });
    }
    return keys;
  }

  // The times of the keys passed, in the order they were visited.
  std::vector<float> passed(const std::vector<EventKey>& keys, const TimelineAdvance& advance)
  {
    std::vector<float> times;
    for (const auto& span : advance.spans)
    {
      forEachPassed(keys, span, [&times](const EventKey& key) { times.push_back(key.time); });
    }
    return times;
  }

  TimelineClip clipWith(TimelineTrack track)
  {
    return { .duration = 5.0f, .tracks = { std::move(track) } };
  }

  void expectProblem(const TimelineClip& clip, const std::string& expected)
  {
    const auto problem = timelineProblem(clip);
    ASSERT_TRUE(problem.has_value()) << expected;
    EXPECT_NE(problem->find(expected), std::string::npos) << *problem;
  }
}

TEST(TimelineTracksTest, EachEaseShapesTheSpanFromItsKey)
{
  const auto sampled = [](const TimelineEase ease, const float time)
  {
    return sampledNumber(fieldTrack({ { .time = 1.0f, .value = 10.0f, .ease = ease },
                                      { .time = 3.0f, .value = 20.0f } }), time);
  };

  for (const auto ease : { TimelineEase::step, TimelineEase::linear, TimelineEase::smooth })
  {
    EXPECT_NEAR(sampled(ease, 1.0f), 10.0f, tolerance);
    EXPECT_NEAR(sampled(ease, 3.0f), 20.0f, tolerance);
  }

  EXPECT_NEAR(sampled(TimelineEase::step, 2.9f), 10.0f, tolerance);
  EXPECT_NEAR(sampled(TimelineEase::linear, 1.5f), 12.5f, tolerance);
  EXPECT_NEAR(sampled(TimelineEase::linear, 2.0f), 15.0f, tolerance);
  EXPECT_NEAR(sampled(TimelineEase::smooth, 1.5f), 11.5625f, tolerance);
  EXPECT_NEAR(sampled(TimelineEase::smooth, 2.0f), 15.0f, tolerance);
}

TEST(TimelineTracksTest, VectorsBlendPerComponent)
{
  const auto halfway = [](const TimelineValue& from, const TimelineValue& to)
  {
    return *sampleTrack(fieldTrack({ { .time = 0.0f, .value = from }, { .time = 1.0f, .value = to } }), 0.5f);
  };

  const auto two = std::get<glm::vec2>(halfway(glm::vec2(0.0f, 2.0f), glm::vec2(4.0f, 6.0f)));
  EXPECT_NEAR(two.x, 2.0f, tolerance);
  EXPECT_NEAR(two.y, 4.0f, tolerance);

  const auto three = std::get<glm::vec3>(halfway(glm::vec3(0.0f), glm::vec3(360.0f, -2.0f, 8.0f)));
  EXPECT_NEAR(three.x, 180.0f, tolerance);
  EXPECT_NEAR(three.y, -1.0f, tolerance);
  EXPECT_NEAR(three.z, 4.0f, tolerance);

  const auto four = std::get<glm::vec4>(halfway(glm::vec4(0.0f), glm::vec4(2.0f, 4.0f, 6.0f, 8.0f)));
  EXPECT_NEAR(four.x, 1.0f, tolerance);
  EXPECT_NEAR(four.w, 4.0f, tolerance);
}

TEST(TimelineTracksTest, BoolsAndStringsStep)
{
  const auto flags = fieldTrack({ { .time = 0.0f, .value = false }, { .time = 2.0f, .value = true } });
  EXPECT_FALSE(std::get<bool>(*sampleTrack(flags, 1.99f)));
  EXPECT_TRUE(std::get<bool>(*sampleTrack(flags, 2.0f)));

  const auto words = fieldTrack({ { .time = 0.0f, .value = std::string("a"), .ease = TimelineEase::smooth },
                                  { .time = 2.0f, .value = std::string("b") } });
  EXPECT_EQ(std::get<std::string>(*sampleTrack(words, 1.99f)), "a");
  EXPECT_EQ(std::get<std::string>(*sampleTrack(words, 2.0f)), "b");
}

TEST(TimelineTracksTest, TheEndsHoldAndAnEmptyTrackGivesNothing)
{
  const auto track = fieldTrack({ { .time = 1.0f, .value = 1.0f }, { .time = 2.0f, .value = 2.0f },
                                  { .time = 4.0f, .value = 4.0f } });
  EXPECT_NEAR(sampledNumber(track, 0.0f), 1.0f, tolerance);
  EXPECT_NEAR(sampledNumber(track, 3.0f), 3.0f, tolerance);
  EXPECT_NEAR(sampledNumber(track, 100.0f), 4.0f, tolerance);

  const auto single = fieldTrack({ { .time = 1.0f, .value = 7.0f } });
  EXPECT_NEAR(sampledNumber(single, 0.0f), 7.0f, tolerance);
  EXPECT_NEAR(sampledNumber(single, 5.0f), 7.0f, tolerance);

  EXPECT_FALSE(sampleTrack(fieldTrack({}), 1.0f).has_value());
}

TEST(TimelineTracksTest, TheActiveCameraKeyIsTheLastAtOrBeforeTheTime)
{
  const CameraTrack track{ .keys = { { .time = 1.0f, .object = someId() }, { .time = 2.0f, .object = someId() } } };

  EXPECT_EQ(activeCameraKey(track, 0.5), nullptr);
  EXPECT_EQ(activeCameraKey(track, 1.0), track.keys.data());
  EXPECT_EQ(activeCameraKey(track, 1.5), track.keys.data());
  EXPECT_EQ(activeCameraKey(track, 2.0), &track.keys[1]);
  EXPECT_EQ(activeCameraKey(track, 9.0), &track.keys[1]);
  EXPECT_EQ(activeCameraKey(CameraTrack{}, 1.0), nullptr);
}

TEST(TimelineTracksTest, ASpanTakesItsEndAndItsStartOnlyWhenAsked)
{
  const auto keys = events({ 0.0f, 1.0f, 2.0f, 3.0f });

  const auto visited = [&keys](const TimelineSpan& span)
  {
    return passed(keys, { .time = span.to, .finished = false, .spans = { span } });
  };

  EXPECT_EQ(visited({ 1.0, 2.0, false }), (std::vector{ 2.0f }));
  EXPECT_EQ(visited({ 1.0, 2.0, true }), (std::vector{ 1.0f, 2.0f }));
  EXPECT_EQ(visited({ 0.0, 0.0, true }), (std::vector{ 0.0f }));
  EXPECT_TRUE(visited({ 1.0, 1.0, false }).empty());
}

TEST(TimelineTracksTest, WithoutLoopingTimeStopsAtTheDuration)
{
  const auto keys = events({ 1.0f, 5.0f });

  const auto inside = advanceTimeline(0.5, 1.0, 5.0, false);
  EXPECT_NEAR(inside.time, 1.5, tolerance);
  EXPECT_FALSE(inside.finished);
  EXPECT_EQ(passed(keys, inside), (std::vector{ 1.0f }));

  const auto past = advanceTimeline(1.5, 100.0, 5.0, false);
  EXPECT_NEAR(past.time, 5.0, tolerance);
  EXPECT_TRUE(past.finished);
  EXPECT_EQ(passed(keys, past), (std::vector{ 5.0f }));

  const auto after = advanceTimeline(past.time, 1.0, 5.0, false);
  EXPECT_TRUE(after.finished);
  EXPECT_TRUE(passed(keys, after).empty());
}

TEST(TimelineTracksTest, LoopingWrapsThroughBothEnds)
{
  const auto keys = events({ 0.0f, 1.0f, 5.0f });

  const auto wrapped = advanceTimeline(4.0, 3.0, 5.0, true);
  EXPECT_NEAR(wrapped.time, 2.0, tolerance);
  EXPECT_FALSE(wrapped.finished);
  ASSERT_EQ(wrapped.spans.size(), 2u);
  EXPECT_FALSE(wrapped.spans[0].includesFrom);
  EXPECT_TRUE(wrapped.spans[1].includesFrom);
  EXPECT_EQ(passed(keys, wrapped), (std::vector{ 5.0f, 0.0f, 1.0f }));

  const auto onTheEnd = advanceTimeline(4.0, 1.0, 5.0, true);
  EXPECT_NEAR(onTheEnd.time, 0.0, tolerance);
  EXPECT_EQ(passed(keys, onTheEnd), (std::vector{ 5.0f, 0.0f }));
}

TEST(TimelineTracksTest, ALongStepPassesTheClipOnceAndTheRemainder)
{
  const auto keys = events({ 0.0f, 1.0f, 5.0f });

  const auto stalled = advanceTimeline(4.0, 5000.0 + 3.0, 5.0, true);
  EXPECT_NEAR(stalled.time, 2.0, tolerance);
  EXPECT_EQ(passed(keys, stalled), (std::vector{ 5.0f, 0.0f, 1.0f, 5.0f, 0.0f, 1.0f }));

  const auto onePass = advanceTimeline(0.5, 5.0, 5.0, true);
  EXPECT_NEAR(onePass.time, 0.5, tolerance);
  EXPECT_EQ(passed(keys, onePass), (std::vector{ 1.0f, 5.0f, 0.0f }));
}

TEST(TimelineTracksTest, BadStepsAndTimesAreClamped)
{
  for (const double seconds : { -1.0, static_cast<double>(notANumber), static_cast<double>(infinity) })
  {
    const auto still = advanceTimeline(2.0, seconds, 5.0, true);
    EXPECT_NEAR(still.time, 2.0, tolerance) << seconds;
  }

  EXPECT_NEAR(advanceTimeline(9.0, 0.0, 5.0, false).time, 5.0, tolerance);
  EXPECT_NEAR(advanceTimeline(-3.0, 1.0, 5.0, false).time, 1.0, tolerance);

  for (const bool loop : { false, true })
  {
    EXPECT_NEAR(advanceTimeline(static_cast<double>(notANumber), 1.0, 5.0, loop).time, 1.0, tolerance) << loop;
  }

  // A clip that stopped at its end and then started to loop wraps at once.
  EXPECT_NEAR(advanceTimeline(5.0, 0.0, 5.0, true).time, 0.0, tolerance);

  const auto noDuration = advanceTimeline(1.0, 1.0, 0.0, true);
  EXPECT_TRUE(noDuration.finished);
  EXPECT_TRUE(noDuration.spans.empty());
}

TEST(TimelineTracksTest, SmallLoopedStepsPassEachEndOncePerPass)
{
  constexpr double duration = 0.5;
  constexpr double step = 1.0 / 60.0;
  const auto keys = events({ 0.0f, 0.5f });

  int starts = 0;
  int ends = 0;
  int wraps = 0;
  double time = 0.0;
  for (int i = 0; i < 1000; ++i)
  {
    const auto advance = advanceTimeline(time, step, duration, true);
    wraps += static_cast<int>(advance.spans.size()) - 1;
    for (const float passedTime : passed(keys, advance))
    {
      (passedTime < 0.25f ? starts : ends) += 1;
    }
    time = advance.time;
    ASSERT_GE(time, 0.0);
    ASSERT_LT(time, duration);
  }

  // 1000 steps are 33 and a third passes.
  EXPECT_EQ(wraps, 33);
  EXPECT_EQ(starts, 33);
  EXPECT_EQ(ends, 33);
  EXPECT_NEAR(time, std::fmod(1000 * step, duration), 1e-9);
}

TEST(TimelineTracksTest, EveryKindOfTrackCanBeUsed)
{
  TimelineClip clip;
  clip.tracks = {
    fieldTrack({}), CameraTrack{}, EventTrack{ .keys = events({ 0.0f, 5.0f }) },
    SoundTrack{ .object = {}, .keys = { { .time = 0.0f, .clip = someId(), .volume = 0.0f },
                                        { .time = 1.0f, .clip = someId(), .volume = 1.0f } } }
  };

  EXPECT_EQ(timelineProblem(clip), std::nullopt);
}

TEST(TimelineTracksTest, ABadDurationIsAProblem)
{
  for (const float duration : { 0.0f, -1.0f, 0.009f, 3601.0f, notANumber, infinity })
  {
    expectProblem({ .duration = duration, .tracks = {} }, "duration");
  }

  EXPECT_EQ(timelineProblem({ .duration = TimelineClip::minDuration, .tracks = {} }), std::nullopt);
  EXPECT_EQ(timelineProblem({ .duration = TimelineClip::maxDuration, .tracks = {} }), std::nullopt);
}

TEST(TimelineTracksTest, BadKeyTimesAreAProblem)
{
  for (const float time : { -0.1f, 5.1f, notANumber, infinity })
  {
    expectProblem(clipWith(EventTrack{ .keys = events({ time }) }), "track 0, key 0: the time");
  }

  expectProblem(clipWith(EventTrack{ .keys = events({ 1.0f, 1.0f }) }), "key 1: the time is not after");
  expectProblem(clipWith(EventTrack{ .keys = events({ 2.0f, 1.0f }) }), "key 1: the time is not after");
}

TEST(TimelineTracksTest, BadFieldTracksAreAProblem)
{
  const std::string longText(TimelineClip::maxTextBytes + 1, 'x');
  const auto withValue = [](const TimelineValue& value)
  {
    return clipWith(fieldTrack({ { .time = 0.0f, .value = value } }));
  };

  expectProblem(withValue(notANumber), "not finite");
  expectProblem(withValue(glm::vec2(0.0f, notANumber)), "not finite");
  expectProblem(withValue(glm::vec3(0.0f, infinity, 0.0f)), "not finite");
  expectProblem(withValue(glm::vec4(0.0f, 0.0f, 0.0f, notANumber)), "not finite");
  expectProblem(withValue(longText), "the value is longer");
  expectProblem(clipWith(fieldTrack({ { .time = 0.0f, .value = 1.0f }, { .time = 1.0f, .value = true } })),
                "key 1: the value is of another type");

  auto track = fieldTrack({});
  track.component = "";
  expectProblem(clipWith(track), "the component is empty");
  track.component = longText;
  expectProblem(clipWith(track), "the component is longer");
  track = fieldTrack({});
  track.field = "";
  expectProblem(clipWith(track), "the field is empty");
  track.field = longText;
  expectProblem(clipWith(track), "the field is longer");
}

TEST(TimelineTracksTest, BadPointKeysAreAProblem)
{
  expectProblem(clipWith(CameraTrack{ .keys = { { .time = 0.0f, .object = {} } } }), "no camera object");
  expectProblem(clipWith(SoundTrack{ .object = {}, .keys = { { .time = 0.0f, .clip = {} } } }), "no sound clip");

  for (const float volume : { -0.1f, 1.1f, notANumber })
  {
    const SoundKey key{ .time = 0.0f, .clip = someId(), .volume = volume };
    expectProblem(clipWith(SoundTrack{ .object = {}, .keys = { key } }), "volume");
  }

  expectProblem(clipWith(EventTrack{ .keys = { { .time = 0.0f, .name = "" } } }), "the event name is empty");
  expectProblem(clipWith(EventTrack{ .keys = { { .time = 0.0f,
                                                 .name = std::string(TimelineClip::maxTextBytes + 1, 'x') } } }),
                "the event name is longer");
}

TEST(TimelineTracksTest, TheLimitsAreInclusive)
{
  TimelineClip clip;
  clip.tracks.assign(TimelineClip::maxTracks, CameraTrack{});
  EXPECT_EQ(timelineProblem(clip), std::nullopt);
  clip.tracks.emplace_back(CameraTrack{});
  expectProblem(clip, "more than 256 tracks");

  std::vector<EventKey> keys;
  for (std::size_t i = 0; i < TimelineClip::maxKeysPerTrack; ++i)
  {
    keys.push_back({ .time = static_cast<float>(i) * 0.001f, .name = std::string(TimelineClip::maxTextBytes, 'x') });
  }
  EXPECT_EQ(timelineProblem(clipWith(EventTrack{ .keys = keys })), std::nullopt);
  keys.push_back({ .time = 5.0f, .name = "e" });
  expectProblem(clipWith(EventTrack{ .keys = keys }), "more than 4096 keys");
}
