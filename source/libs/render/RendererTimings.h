#ifndef RENDERERTIMINGS_H
#define RENDERERTIMINGS_H

#include <History.h>
#include <ProfileScope.h>
#include <ProfileStats.h>
#include <ProfilerView.h>
#include <ScopeTree.h>
#include <VulkanEngine/components/profiler/FrameStatistics.h>
#include <algorithm>
#include <array>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <limits>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

// The renderer's published GPU pass and CPU stage timings, kept as profile histories so the profiler views can read
// them like a lane. Main thread only.
class RendererTimings {
public:
  // The CPU samples' counter slot holding the time spent blocked, in microseconds.
  static constexpr std::size_t waitCounter = 0;

  explicit RendererTimings(const std::size_t capacity)
    : m_gpu{profile::ScopeTree{}, profile::History(capacity)},
      m_cpu{profile::ScopeTree{}, profile::History(capacity)}
  {
  }

  // The renderer republishes a frame until the next one finishes, so a repeated frame number is ignored.
  void record(const vke::FrameStatistics& frame, const std::chrono::steady_clock::time_point now)
  {
    if (frame.frameNumber == 0 || frame.frameNumber == m_lastFrame)
    {
      return;
    }

    m_lastFrame = frame.frameNumber;
    m_gpuAvailable = frame.gpu.available;

    auto cpu = makeSample(frame.frameNumber, frame.cpu.frameMilliseconds, now);
    cpu.counters[waitCounter] = toMicros(frame.cpu.waitMilliseconds);
    push(m_cpu, frame.cpu.spans, cpu);

    // An unreadable frame reports no spans; a zero sample would drag the averages down.
    if (frame.gpu.available && !frame.gpu.spans.empty())
    {
      auto gpu = makeSample(frame.frameNumber, frame.gpu.frameMilliseconds, now);
      push(m_gpu, frame.gpu.spans, gpu);
    }
  }

  // nullopt until a frame has arrived.
  [[nodiscard]] std::optional<bool> gpuAvailable() const
  {
    return m_gpuAvailable;
  }

  [[nodiscard]] const profile::History& gpuHistory() const
  {
    return m_gpu.history;
  }

  [[nodiscard]] const profile::History& cpuHistory() const
  {
    return m_cpu.history;
  }

  [[nodiscard]] std::vector<profile::ViewNode> gpuNodes() const
  {
    return profile::viewNodes(m_gpu.tree);
  }

  [[nodiscard]] std::vector<profile::ViewNode> cpuNodes() const
  {
    return profile::viewNodes(m_cpu.tree);
  }

private:
  struct TimingLane {
    profile::ScopeTree tree;
    profile::History history;
  };

  TimingLane m_gpu;
  TimingLane m_cpu;
  uint64_t m_lastFrame = 0;
  std::optional<bool> m_gpuAvailable;

  // Reused, so recording a frame does not allocate for each span.
  std::vector<profile::NodeId> m_nodeOfSpan;
  std::string m_waitName;

  [[nodiscard]] static uint32_t toMicros(const double milliseconds)
  {
    constexpr auto largest = std::numeric_limits<uint32_t>::max();
    const double micros = milliseconds * 1000.0;

    // Written this way round so NaN is caught too.
    if (!(micros > 0.0))
    {
      return 0;
    }

    return micros >= static_cast<double>(largest) ? largest : static_cast<uint32_t>(micros + 0.5);
  }

  // The sample ends at now, since profile::windowSize works on sample ends.
  [[nodiscard]] static profile::Sample makeSample(const uint64_t sequence, const double milliseconds,
                                                  const std::chrono::steady_clock::time_point now)
  {
    profile::Sample sample;
    sample.sequence = sequence;
    sample.wallMicros = toMicros(milliseconds);
    const auto end = std::chrono::duration_cast<std::chrono::nanoseconds>(now.time_since_epoch()).count();
    sample.startNanos = static_cast<int64_t>(end) - static_cast<int64_t>(sample.wallMicros) * 1000;

    return sample;
  }

  [[nodiscard]] std::string_view spanName(const vke::TimingSpan& span)
  {
    if (!span.wait)
    {
      return span.name;
    }

    m_waitName.assign(span.name);
    m_waitName += " (wait)";

    return m_waitName;
  }

  // nullopt when the parent is invalid or has no node, so nothing lands under a wrong one. Node 0 is the root,
  // which no span maps to, and so marks a span without a node.
  [[nodiscard]] std::optional<profile::NodeId> parentNode(const vke::TimingSpan& span, const std::size_t index) const
  {
    if (span.parent == vke::TimingSpan::noParent)
    {
      return profile::NodeId{0};
    }

    if (span.parent >= index || m_nodeOfSpan[span.parent] == 0)
    {
      return std::nullopt;
    }

    return m_nodeOfSpan[span.parent];
  }

  void push(TimingLane& lane, const std::vector<vke::TimingSpan>& spans, profile::Sample& sample)
  {
    m_nodeOfSpan.assign(spans.size(), 0);

    for (std::size_t i = 0; i < spans.size(); ++i)
    {
      const auto parent = parentNode(spans[i], i);

      if (!parent)
      {
        continue;
      }

      const auto node = lane.tree.child(*parent, profile::internName(spanName(spans[i])));

      if (node)
      {
        m_nodeOfSpan[i] = *node;
        addSpan(sample, *node, toMicros(spans[i].durationMilliseconds));
      }
    }

    lane.history.push(sample);
  }

  // Same-named siblings share a node, so their time and calls add up.
  static void addSpan(profile::Sample& sample, const profile::NodeId node, const uint32_t micros)
  {
    const uint64_t total = static_cast<uint64_t>(sample.nodeMicros[node]) + micros;
    sample.nodeMicros[node] = static_cast<uint32_t>(
      std::min<uint64_t>(total, std::numeric_limits<uint32_t>::max()));

    if (sample.nodeCalls[node] < std::numeric_limits<uint16_t>::max())
    {
      ++sample.nodeCalls[node];
    }
  }
};

namespace rendererTimings {
  struct CpuFigures {
    double frameMillis = 0.0;
    double workMillis = 0.0;
    double waitMillis = 0.0;
  };

  // Averages over the window; nullopt before the first frame.
  [[nodiscard]] inline std::optional<CpuFigures> cpuFigures(const RendererTimings& timings, const double seconds)
  {
    const auto& history = timings.cpuHistory();
    const std::size_t window = profile::windowSize(history, seconds);

    if (window == 0)
    {
      return std::nullopt;
    }

    CpuFigures figures;
    figures.frameMillis = profile::summarizeWall(history, window).average / 1000.0;
    figures.waitMillis = static_cast<double>(profile::sumCounter(history, window, RendererTimings::waitCounter)) /
                         static_cast<double>(window) / 1000.0;
    figures.workMillis = std::max(figures.frameMillis - figures.waitMillis, 0.0);

    return figures;
  }

  // Why there are no GPU figures, or empty when there are.
  [[nodiscard]] inline std::string_view gpuNotice(const RendererTimings& timings)
  {
    if (timings.gpuAvailable() == false)
    {
      return "GPU timing is not supported on this device";
    }

    return timings.gpuHistory().size() == 0 ? "waiting for the first finished frame" : "";
  }

  [[nodiscard]] inline std::string gpuHeading(const RendererTimings& timings, const double seconds)
  {
    if (const auto notice = gpuNotice(timings); !notice.empty())
    {
      return "GPU passes  " + std::string(notice);
    }

    const auto& history = timings.gpuHistory();
    const auto wall = profile::summarizeWall(history, profile::windowSize(history, seconds));
    char buffer[128];
    std::snprintf(buffer, sizeof(buffer), "GPU passes  avg %.2f ms  p95 %.2f ms  max %.2f ms", wall.average / 1000.0,
                  wall.p95 / 1000.0, wall.max / 1000.0);

    return buffer;
  }

  [[nodiscard]] inline std::string cpuHeading(const RendererTimings& timings, const double seconds)
  {
    const auto figures = cpuFigures(timings, seconds);

    if (!figures)
    {
      return "Frame CPU stages  waiting for the first finished frame";
    }

    char buffer[128];
    std::snprintf(buffer, sizeof(buffer), "Frame CPU stages  avg %.2f ms  (%.2f ms working, %.2f ms waiting)",
                  figures->frameMillis, figures->workMillis, figures->waitMillis);

    return buffer;
  }

  struct PassFigure {
    std::string name;
    double averageMicros = 0.0;
  };

  // The passes with the most time of their own (window average less the direct children's), ties by name. Summed in
  // one pass, without the breakdown's percentiles, since the client overlay asks every frame.
  [[nodiscard]] inline std::vector<PassFigure> slowestPasses(const profile::History& history,
                                                             const std::vector<profile::ViewNode>& nodes,
                                                             const std::size_t window, const std::size_t count)
  {
    const std::size_t samples = std::min(window, history.size());
    const std::size_t nodeCount = std::min(nodes.size(), profile::maxNodes);
    std::array<uint64_t, profile::maxNodes> totals{};

    for (std::size_t i = history.size() - samples; i < history.size(); ++i)
    {
      const auto& sample = history.at(i);

      for (std::size_t node = 1; node < nodeCount; ++node)
      {
        totals[node] += sample.nodeMicros[node];
      }
    }

    std::array<uint64_t, profile::maxNodes> children{};

    for (std::size_t node = 1; node < nodeCount; ++node)
    {
      if (nodes[node].parent < nodeCount)
      {
        children[nodes[node].parent] += totals[node];
      }
    }

    std::vector<PassFigure> passes;

    for (std::size_t node = 1; node < nodeCount; ++node)
    {
      if (totals[node] > children[node])
      {
        const auto own = static_cast<double>(totals[node] - children[node]);
        passes.push_back({nodes[node].name, own / static_cast<double>(samples)});
      }
    }

    std::ranges::sort(passes, [](const PassFigure& a, const PassFigure& b)
    {
      return a.averageMicros != b.averageMicros ? a.averageMicros > b.averageMicros : a.name < b.name;
    });
    passes.resize(std::min(passes.size(), count));

    return passes;
  }

  // The client overlay's text: the GPU average and its slowest passes, then the whole frame's CPU time.
  [[nodiscard]] inline std::vector<std::string> overlayLines(const RendererTimings& timings, const double seconds,
                                                             const std::size_t passes)
  {
    std::vector<std::string> lines;
    char buffer[128];

    if (const auto notice = gpuNotice(timings); !notice.empty())
    {
      lines.push_back("gpu  " + std::string(notice));
    }
    else
    {
      const auto& history = timings.gpuHistory();
      const std::size_t window = profile::windowSize(history, seconds);
      std::snprintf(buffer, sizeof(buffer), "gpu %.1f ms", profile::summarizeWall(history, window).average / 1000.0);
      lines.emplace_back(buffer);

      for (const auto& row : slowestPasses(history, timings.gpuNodes(), window, passes))
      {
        std::snprintf(buffer, sizeof(buffer), "  %s  %.2f ms", row.name.c_str(), row.averageMicros / 1000.0);
        lines.emplace_back(buffer);
      }
    }

    if (const auto figures = cpuFigures(timings, seconds))
    {
      std::snprintf(buffer, sizeof(buffer), "cpu  %.1f ms working  %.1f ms waiting", figures->workMillis,
                    figures->waitMillis);
      lines.emplace_back(buffer);
    }

    return lines;
  }
}

#endif
