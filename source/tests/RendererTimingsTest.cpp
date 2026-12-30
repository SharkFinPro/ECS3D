#include <gtest/gtest.h>

#include <ProfilerView.h>
#include <RendererTimings.h>

#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace {
  constexpr uint32_t top = vke::TimingSpan::noParent;
  constexpr auto largestMicros = std::numeric_limits<uint32_t>::max();

  vke::TimingSpan span(const std::string_view name, const uint32_t parent, const double millis, const bool wait = false)
  {
    vke::TimingSpan result;
    result.name = name;
    result.parent = parent;
    result.durationMilliseconds = millis;
    result.wait = wait;

    return result;
  }

  vke::FrameStatistics frameOf(const uint64_t number, const std::vector<vke::TimingSpan>& gpu = {},
                               const std::vector<vke::TimingSpan>& cpu = {})
  {
    vke::FrameStatistics frame;
    frame.frameNumber = number;
    frame.cpu.frameMilliseconds = 8.0;
    frame.cpu.waitMilliseconds = 3.0;
    frame.cpu.spans = cpu;
    frame.gpu.available = true;
    frame.gpu.frameMilliseconds = 4.0;
    frame.gpu.spans = gpu;

    return frame;
  }

  std::chrono::steady_clock::time_point at(const int seconds)
  {
    return std::chrono::steady_clock::time_point(std::chrono::seconds(seconds));
  }

  std::optional<std::size_t> nodeNamed(const std::vector<profile::ViewNode>& nodes, const std::string_view name,
                                       const std::size_t parent = 0)
  {
    for (std::size_t i = 1; i < nodes.size(); ++i)
    {
      if (nodes[i].name == name && nodes[i].parent == parent)
      {
        return i;
      }
    }

    return std::nullopt;
  }
}

TEST(RendererTimings, KeepsValuesAndHierarchy)
{
  RendererTimings timings(8);
  timings.record(frameOf(7, {span("Offscreen", top, 3.0), span("View", 0, 2.0), span("Scene", 1, 1.25)}), at(1));

  const auto nodes = timings.gpuNodes();
  const auto offscreen = nodeNamed(nodes, "Offscreen");
  ASSERT_TRUE(offscreen);
  const auto view = nodeNamed(nodes, "View", *offscreen);
  ASSERT_TRUE(view);
  const auto scene = nodeNamed(nodes, "Scene", *view);
  ASSERT_TRUE(scene);

  const auto& sample = timings.gpuHistory().newest();
  EXPECT_EQ(sample.sequence, 7u);
  EXPECT_EQ(sample.wallMicros, 4000u);
  EXPECT_EQ(sample.nodeMicros[*offscreen], 3000u);
  EXPECT_EQ(sample.nodeMicros[*view], 2000u);
  EXPECT_EQ(sample.nodeMicros[*scene], 1250u);
  EXPECT_EQ(timings.cpuHistory().newest().wallMicros, 8000u);
}

TEST(RendererTimings, MergesSiblingsButNotTheSameNameElsewhere)
{
  RendererTimings timings(8);
  timings.record(frameOf(1, {span("Offscreen", top, 9.0), span("Shadow", 0, 1.0), span("Shadow", 0, 2.0),
                             span("Swapchain", top, 5.0), span("Shadow", 3, 4.0)}),
                 at(1));

  const auto nodes = timings.gpuNodes();
  const auto offscreen = nodeNamed(nodes, "Offscreen");
  const auto swapchain = nodeNamed(nodes, "Swapchain");
  ASSERT_TRUE(offscreen);
  ASSERT_TRUE(swapchain);
  const auto first = nodeNamed(nodes, "Shadow", *offscreen);
  const auto second = nodeNamed(nodes, "Shadow", *swapchain);
  ASSERT_TRUE(first);
  ASSERT_TRUE(second);
  EXPECT_NE(*first, *second);

  const auto& sample = timings.gpuHistory().newest();
  EXPECT_EQ(sample.nodeMicros[*first], 3000u);
  EXPECT_EQ(sample.nodeCalls[*first], 2u);
  EXPECT_EQ(sample.nodeMicros[*second], 4000u);
  EXPECT_EQ(sample.nodeCalls[*second], 1u);
}

TEST(RendererTimings, IgnoresRepeatedAndUnpublishedFrames)
{
  RendererTimings timings(8);
  timings.record(frameOf(0, {span("Offscreen", top, 1.0)}), at(1));
  EXPECT_EQ(timings.cpuHistory().size(), 0u);
  EXPECT_FALSE(timings.gpuAvailable().has_value());

  timings.record(frameOf(1, {span("Offscreen", top, 1.0)}), at(2));
  timings.record(frameOf(1, {span("Offscreen", top, 1.0)}), at(3));
  EXPECT_EQ(timings.cpuHistory().size(), 1u);
  EXPECT_EQ(timings.gpuHistory().size(), 1u);

  timings.record(frameOf(2, {span("Offscreen", top, 1.0)}), at(4));
  EXPECT_EQ(timings.gpuHistory().size(), 2u);
}

TEST(RendererTimings, SkipsTheGpuSampleOfAnUnreadableFrame)
{
  RendererTimings timings(8);
  timings.record(frameOf(1), at(1));
  EXPECT_EQ(timings.gpuHistory().size(), 0u);
  EXPECT_EQ(timings.cpuHistory().size(), 1u);
  EXPECT_EQ(timings.gpuAvailable(), std::optional(true));
  EXPECT_EQ(rendererTimings::gpuNotice(timings), "waiting for the first finished frame");

  timings.record(frameOf(2, {span("Offscreen", top, 1.0)}), at(2));
  EXPECT_EQ(timings.gpuHistory().size(), 1u);
}

TEST(RendererTimings, MarksWaitsAndCountsTheWaitedTime)
{
  RendererTimings timings(8);
  timings.record(frameOf(1, {}, {span("Acquire", top, 2.0, true), span("Views", top, 1.0)}), at(1));

  const auto nodes = timings.cpuNodes();
  EXPECT_TRUE(nodeNamed(nodes, "Acquire (wait)"));
  EXPECT_TRUE(nodeNamed(nodes, "Views"));
  EXPECT_FALSE(nodeNamed(nodes, "Acquire"));
  EXPECT_EQ(timings.cpuHistory().newest().counters[RendererTimings::waitCounter], 3000);
}

TEST(RendererTimings, DropsDescendantsOfSpansPastTheNodeCap)
{
  std::vector<std::string> names;

  for (std::size_t i = 0; i + 1 < profile::maxNodes; ++i)
  {
    names.push_back("pass " + std::to_string(i));
  }

  std::vector<vke::TimingSpan> spans;

  for (const auto& name : names)
  {
    spans.push_back(span(name, top, 1.0));
  }

  const auto dropped = static_cast<uint32_t>(spans.size());
  spans.push_back(span("one too many", top, 1.0));
  spans.push_back(span("pass 0", dropped, 1.0));
  spans.push_back(span("pass 1", top, 1.0));

  RendererTimings timings(2);
  timings.record(frameOf(1, spans), at(1));

  const auto nodes = timings.gpuNodes();
  EXPECT_EQ(nodes.size(), profile::maxNodes);
  EXPECT_FALSE(nodeNamed(nodes, "one too many"));

  const auto first = nodeNamed(nodes, "pass 0");
  const auto second = nodeNamed(nodes, "pass 1");
  ASSERT_TRUE(first);
  ASSERT_TRUE(second);

  const auto& sample = timings.gpuHistory().newest();
  EXPECT_EQ(sample.nodeCalls[*first], 1u);
  EXPECT_EQ(sample.nodeCalls[*second], 2u);
}

TEST(RendererTimings, SkipsSpansWithABadParent)
{
  RendererTimings timings(8);
  timings.record(frameOf(1, {span("Good", top, 1.0), span("Self", 1, 1.0), span("Later", 3, 1.0),
                             span("Outside", 99, 1.0), span("Child", 1, 1.0), span("Fine", 0, 1.0)}),
                 at(1));

  const auto nodes = timings.gpuNodes();
  const auto good = nodeNamed(nodes, "Good");
  ASSERT_TRUE(good);
  EXPECT_TRUE(nodeNamed(nodes, "Fine", *good));
  EXPECT_EQ(nodes.size(), 3u);
}

TEST(RendererTimings, RoundsClampsAndSaturates)
{
  std::vector<vke::TimingSpan> spans{
    span("up", top, 0.0016), span("down", top, 0.0014), span("negative", top, -1.0),
    span("nan", top, std::nan("")), span("huge", top, 1e12), span("huge", top, 1e12)
  };
  spans.insert(spans.end(), 70000, span("many", top, 0.001));

  RendererTimings timings(2);
  timings.record(frameOf(1, spans), at(1));

  const auto nodes = timings.gpuNodes();
  const auto& sample = timings.gpuHistory().newest();

  const auto micros = [&](const std::string_view name)
  {
    const auto node = nodeNamed(nodes, name);
    return node ? sample.nodeMicros[*node] : 12345u;
  };

  EXPECT_EQ(micros("up"), 2u);
  EXPECT_EQ(micros("down"), 1u);
  EXPECT_EQ(micros("negative"), 0u);
  EXPECT_EQ(micros("nan"), 0u);
  EXPECT_EQ(micros("huge"), largestMicros);
  EXPECT_EQ(micros("many"), 70000u);

  const auto many = nodeNamed(nodes, "many");
  ASSERT_TRUE(many);
  EXPECT_EQ(sample.nodeCalls[*many], std::numeric_limits<uint16_t>::max());
}

TEST(RendererTimings, EndsEachSampleAtTheRecordingTime)
{
  RendererTimings timings(8);

  for (const int seconds : {1, 2, 8, 10})
  {
    timings.record(frameOf(static_cast<uint64_t>(seconds)), at(seconds));
  }

  const auto& newest = timings.cpuHistory().newest();
  EXPECT_EQ(newest.startNanos + static_cast<int64_t>(newest.wallMicros) * 1000, 10'000'000'000);
  EXPECT_EQ(profile::windowSize(timings.cpuHistory(), 5.0), 2u);
  EXPECT_EQ(profile::windowSize(timings.cpuHistory(), 20.0), 4u);
}

namespace {
  std::vector<std::string> passNames(const RendererTimings& timings, const std::size_t window, const std::size_t count)
  {
    std::vector<std::string> names;

    for (const auto& pass :
         rendererTimings::slowestPasses(timings.gpuHistory(), timings.gpuNodes(), window, count))
    {
      names.push_back(pass.name);
    }

    return names;
  }
}

TEST(RendererTimings, RanksPassesByTheirOwnTime)
{
  RendererTimings timings(8);
  timings.record(frameOf(1, {span("Offscreen", top, 10.0), span("A", 0, 3.0), span("B", 0, 5.0), span("C", 0, 1.0),
                             span("Swapchain", top, 1.0)}),
                 at(1));

  EXPECT_EQ(passNames(timings, 1, 3), (std::vector<std::string>{"B", "A", "C"}));
  EXPECT_EQ(passNames(timings, 1, 10), (std::vector<std::string>{"B", "A", "C", "Offscreen", "Swapchain"}));
  EXPECT_TRUE(passNames(timings, 0, 10).empty());
}

TEST(RendererTimings, ListsAParentWithTimeOfItsOwnOverTheWindow)
{
  RendererTimings timings(8);
  timings.record(frameOf(1, {span("Scene", top, 4.0), span("Overlays", 0, 0.001)}), at(1));
  timings.record(frameOf(2, {span("Scene", top, 2.0), span("Overlays", 0, 0.001)}), at(2));

  const auto passes = rendererTimings::slowestPasses(timings.gpuHistory(), timings.gpuNodes(), 2, 5);
  ASSERT_EQ(passes.size(), 2u);
  EXPECT_EQ(passes[0].name, "Scene");
  EXPECT_NEAR(passes[0].averageMicros, 2999.0, 1e-9);
  EXPECT_EQ(passes[1].name, "Overlays");
  EXPECT_NEAR(passes[1].averageMicros, 1.0, 1e-9);
}

TEST(RendererTimings, DropsAParentItsChildrenExceed)
{
  RendererTimings timings(8);
  timings.record(frameOf(1, {span("Offscreen", top, 2.0), span("A", 0, 1.5), span("B", 0, 1.0)}), at(1));

  EXPECT_EQ(passNames(timings, 1, 5), (std::vector<std::string>{"A", "B"}));
}

TEST(RendererTimings, DescribesTheWaitingState)
{
  const RendererTimings timings(8);

  EXPECT_EQ(rendererTimings::gpuHeading(timings, 5.0), "GPU passes  waiting for the first finished frame");
  EXPECT_EQ(rendererTimings::cpuHeading(timings, 5.0),
            "Frame CPU stages  waiting for the first finished frame");
  EXPECT_FALSE(rendererTimings::cpuFigures(timings, 5.0));
  EXPECT_EQ(rendererTimings::overlayLines(timings, 5.0, 5),
            (std::vector<std::string>{"gpu  waiting for the first finished frame"}));
}

TEST(RendererTimings, DescribesADeviceWithoutGpuTiming)
{
  auto frame = frameOf(1);
  frame.gpu.available = false;

  RendererTimings timings(8);
  timings.record(frame, at(1));

  EXPECT_EQ(timings.gpuHistory().size(), 0u);
  EXPECT_EQ(rendererTimings::gpuHeading(timings, 5.0), "GPU passes  GPU timing is not supported on this device");
  EXPECT_EQ(rendererTimings::overlayLines(timings, 5.0, 5),
            (std::vector<std::string>{"gpu  GPU timing is not supported on this device",
                                      "cpu  5.0 ms working  3.0 ms waiting"}));
}

TEST(RendererTimings, DescribesLiveFigures)
{
  RendererTimings timings(8);
  timings.record(frameOf(1, {span("Offscreen", top, 3.5)}), at(1));

  const auto figures = rendererTimings::cpuFigures(timings, 5.0);
  ASSERT_TRUE(figures);
  EXPECT_NEAR(figures->frameMillis, 8.0, 1e-9);
  EXPECT_NEAR(figures->workMillis, 5.0, 1e-9);
  EXPECT_NEAR(figures->waitMillis, 3.0, 1e-9);

  EXPECT_EQ(rendererTimings::gpuHeading(timings, 5.0), "GPU passes  avg 4.00 ms  p95 4.00 ms  max 4.00 ms");
  EXPECT_EQ(rendererTimings::cpuHeading(timings, 5.0),
            "Frame CPU stages  avg 8.00 ms  (5.00 ms working, 3.00 ms waiting)");
  EXPECT_EQ(rendererTimings::overlayLines(timings, 5.0, 5),
            (std::vector<std::string>{"gpu 4.0 ms", "  Offscreen  3.50 ms",
                                      "cpu  5.0 ms working  3.0 ms waiting"}));
}

namespace {
  vke::FrameStatistics timedFrame(const uint64_t number, const double gpuMillis, const double cpuMillis,
                                  const double waitMillis, const std::vector<vke::TimingSpan>& passes)
  {
    auto frame = frameOf(number, passes);
    frame.gpu.frameMilliseconds = gpuMillis;
    frame.cpu.frameMilliseconds = cpuMillis;
    frame.cpu.waitMilliseconds = waitMillis;

    return frame;
  }
}

TEST(RendererTimings, FiguresCoverOnlyTheWindow)
{
  RendererTimings timings(8);
  timings.record(timedFrame(1, 2.0, 6.0, 1.0, {span("Offscreen", top, 1.5), span("Gone", top, 0.5)}), at(1));
  timings.record(timedFrame(2, 8.0, 20.0, 9.0, {span("Offscreen", top, 6.0)}), at(20));

  const auto newest = rendererTimings::cpuFigures(timings, 5.0);
  ASSERT_TRUE(newest);
  EXPECT_NEAR(newest->frameMillis, 20.0, 1e-9);
  EXPECT_NEAR(newest->workMillis, 11.0, 1e-9);
  EXPECT_NEAR(newest->waitMillis, 9.0, 1e-9);
  EXPECT_EQ(rendererTimings::gpuHeading(timings, 5.0), "GPU passes  avg 8.00 ms  p95 8.00 ms  max 8.00 ms");
  EXPECT_EQ(rendererTimings::cpuHeading(timings, 5.0),
            "Frame CPU stages  avg 20.00 ms  (11.00 ms working, 9.00 ms waiting)");
  EXPECT_EQ(rendererTimings::overlayLines(timings, 5.0, 5),
            (std::vector<std::string>{"gpu 8.0 ms", "  Offscreen  6.00 ms",
                                      "cpu  11.0 ms working  9.0 ms waiting"}));

  const auto both = rendererTimings::cpuFigures(timings, 30.0);
  ASSERT_TRUE(both);
  EXPECT_NEAR(both->frameMillis, 13.0, 1e-9);
  EXPECT_NEAR(both->workMillis, 8.0, 1e-9);
  EXPECT_NEAR(both->waitMillis, 5.0, 1e-9);
  EXPECT_EQ(rendererTimings::gpuHeading(timings, 30.0), "GPU passes  avg 5.00 ms  p95 8.00 ms  max 8.00 ms");
  EXPECT_EQ(rendererTimings::cpuHeading(timings, 30.0),
            "Frame CPU stages  avg 13.00 ms  (8.00 ms working, 5.00 ms waiting)");
  EXPECT_EQ(rendererTimings::overlayLines(timings, 30.0, 5),
            (std::vector<std::string>{"gpu 5.0 ms", "  Offscreen  3.75 ms", "  Gone  0.25 ms",
                                      "cpu  8.0 ms working  5.0 ms waiting"}));

  EXPECT_EQ(passNames(timings, 1, 5), (std::vector<std::string>{"Offscreen"}));
  EXPECT_EQ(passNames(timings, 2, 5), (std::vector<std::string>{"Offscreen", "Gone"}));
}

TEST(RendererTimings, LimitsTheOverlayPasses)
{
  RendererTimings timings(8);
  timings.record(frameOf(1, {span("A", top, 4.0), span("B", top, 3.0), span("C", top, 2.0), span("D", top, 1.0)}),
                 at(1));

  EXPECT_EQ(rendererTimings::overlayLines(timings, 5.0, 2),
            (std::vector<std::string>{"gpu 4.0 ms", "  A  4.00 ms", "  B  3.00 ms",
                                      "cpu  5.0 ms working  3.0 ms waiting"}));
  EXPECT_EQ(rendererTimings::overlayLines(timings, 5.0, 10).size(), 6u);
}

TEST(RendererTimings, CopyDoesNotFollowLaterRecords)
{
  RendererTimings timings(8);
  timings.record(frameOf(1, {span("Offscreen", top, 1.0)}), at(1));

  const RendererTimings frozen = timings;
  timings.record(frameOf(2, {span("Swapchain", top, 1.0)}), at(2));

  EXPECT_EQ(timings.gpuHistory().size(), 2u);
  EXPECT_TRUE(nodeNamed(timings.gpuNodes(), "Swapchain"));
  EXPECT_EQ(frozen.gpuHistory().size(), 1u);
  EXPECT_TRUE(nodeNamed(frozen.gpuNodes(), "Offscreen"));
  EXPECT_FALSE(nodeNamed(frozen.gpuNodes(), "Swapchain"));
}
