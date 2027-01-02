#include "BlendSpace.h"
#include <algorithm>
#include <cmath>

namespace {
  std::optional<std::string> entryProblem(const std::vector<BlendSpaceEntry>& entries, const std::size_t index)
  {
    const auto name = "entry " + std::to_string(index);
    const auto& [clip, value] = entries[index];

    if (clip.is_nil())
    {
      return name + " has no clip";
    }

    if (!std::isfinite(value))
    {
      return name + " has a value that is not finite";
    }

    if (index > 0 && !(value > entries[index - 1].value))
    {
      return name + " does not have a higher value than the one before";
    }

    return std::nullopt;
  }
}

std::optional<std::string> blendSpaceProblem(const BlendSpace& space)
{
  if (space.skeleton.is_nil())
  {
    return "its skeleton is nil";
  }

  if (space.entries.size() < BlendSpace::minEntries || space.entries.size() > BlendSpace::maxEntries)
  {
    return "it needs " + std::to_string(BlendSpace::minEntries) + " to " + std::to_string(BlendSpace::maxEntries) +
           " entries";
  }

  for (std::size_t i = 0; i < space.entries.size(); ++i)
  {
    if (auto problem = entryProblem(space.entries, i))
    {
      return problem;
    }
  }

  return std::nullopt;
}

BlendSpaceSample sampleBlendSpace(const BlendSpace& space, const float parameter)
{
  const auto& entries = space.entries;
  if (entries.size() < BlendSpace::minEntries)
  {
    return {};
  }

  const float at = std::isfinite(parameter) ? parameter : entries.front().value;
  if (at <= entries.front().value)
  {
    return {};
  }

  const std::size_t last = entries.size() - 1;
  if (at >= entries.back().value)
  {
    return { last, last, 0.0f };
  }

  // The last entry is left out of the search, so that the index stays in range whatever the values are.
  const auto above = std::find_if(entries.begin() + 1, entries.end() - 1,
                                  [at](const BlendSpaceEntry& entry) { return entry.value > at; });
  const auto to = static_cast<std::size_t>(above - entries.begin());
  const std::size_t from = to - 1;
  if (entries[from].value == at)
  {
    return { from, from, 0.0f };
  }

  // As doubles, since the distance between two floats can be above the float range.
  const double low = entries[from].value;
  const double weight = (static_cast<double>(at) - low) / (static_cast<double>(entries[to].value) - low);

  return { from, to, static_cast<float>(weight) };
}
