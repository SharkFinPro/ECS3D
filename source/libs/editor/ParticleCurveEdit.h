#ifndef PARTICLECURVEEDIT_H
#define PARTICLECURVEEDIT_H

#include <glm/glm.hpp>
#include <particles/ParticleEffect.h>
#include <algorithm>
#include <cmath>
#include <cstddef>
#include <optional>
#include <vector>

// The key logic behind the over-life curve and gradient editors, with no ImGui. Evaluation matches the particle
// shader: piecewise linear by key time, flat before the first key and from the last key on, and of keys with equal
// times the later one counts at and after that time.
namespace particleCurveEdit {
  inline void clampKey(ParticleCurveKey& key)
  {
    key.value = std::isfinite(key.value) ? std::clamp(key.value, 0.0f, ParticleLayer::maxOverLifeValue) : 1.0f;
  }

  inline void clampKey(ParticleColorKey& key)
  {
    for (int i = 0; i < 4; ++i)
    {
      const float maxValue = i == 3 ? 1.0f : ParticleLayer::maxColorChannel;
      key.color[i] = std::isfinite(key.color[i]) ? std::clamp(key.color[i], 0.0f, maxValue) : 1.0f;
    }
  }

  [[nodiscard]] inline float clampTime(const float t)
  {
    return std::isfinite(t) ? std::clamp(t, 0.0f, 1.0f) : 0.0f;
  }

  struct Segment {
    size_t from = 0;
    size_t to = 0;
    float blend = 0.0f;
  };

  // The two keys t falls between, and how far along; from == to outside the keys. keys must not be empty.
  template <typename Key>
  [[nodiscard]] Segment locate(const std::vector<Key>& keys, const float t)
  {
    const auto after = std::upper_bound(keys.begin(), keys.end(), t, [](const float time, const Key& key)
    {
      return time < key.t;
    });
    const size_t next = static_cast<size_t>(after - keys.begin());

    if (next == 0)
    {
      return {0, 0, 0.0f};
    }

    if (next == keys.size())
    {
      return {next - 1, next - 1, 0.0f};
    }

    const Key& a = keys[next - 1];
    const Key& b = keys[next];

    return {next - 1, next, (t - a.t) / (b.t - a.t)};
  }

  [[nodiscard]] inline float evaluate(const std::vector<ParticleCurveKey>& keys, const float t)
  {
    if (keys.empty())
    {
      return 1.0f;
    }

    const Segment segment = locate(keys, std::isfinite(t) ? t : 0.0f);

    return std::lerp(keys[segment.from].value, keys[segment.to].value, segment.blend);
  }

  // An empty gradient is white fading out.
  [[nodiscard]] inline glm::vec4 evaluate(const std::vector<ParticleColorKey>& keys, const float t)
  {
    const float time = std::isfinite(t) ? t : 0.0f;

    if (keys.empty())
    {
      return {1.0f, 1.0f, 1.0f, 1.0f - std::clamp(time, 0.0f, 1.0f)};
    }

    const Segment segment = locate(keys, time);

    return glm::mix(keys[segment.from].color, keys[segment.to].color, segment.blend);
  }

  template <typename Key>
  std::optional<size_t> addKey(std::vector<Key>& keys, Key key)
  {
    if (keys.size() >= ParticleEffect::maxCurveKeys)
    {
      return std::nullopt;
    }

    key.t = clampTime(key.t);
    clampKey(key);

    const auto at = std::upper_bound(keys.begin(), keys.end(), key.t, [](const float time, const Key& other)
    {
      return time < other.t;
    });
    const size_t index = static_cast<size_t>(at - keys.begin());
    keys.insert(at, key);

    return index;
  }

  // The new key sits on the existing curve, so adding it does not change the curve's shape.
  inline std::optional<size_t> addKeyAt(std::vector<ParticleCurveKey>& keys, const float t)
  {
    const float time = clampTime(t);

    return addKey(keys, ParticleCurveKey{time, evaluate(keys, time)});
  }

  inline std::optional<size_t> addKeyAt(std::vector<ParticleColorKey>& keys, const float t)
  {
    if (keys.size() >= ParticleEffect::maxCurveKeys)
    {
      return std::nullopt;
    }

    const float time = clampTime(t);
    const glm::vec4 color = evaluate(keys, time);

    if (keys.empty())
    {
      keys.push_back({0.0f, glm::vec4(1.0f)});
      keys.push_back({1.0f, glm::vec4(1.0f, 1.0f, 1.0f, 0.0f)});
    }

    return addKey(keys, ParticleColorKey{time, color});
  }

  // Returns the key's index after the move. A key that lands on a neighbor's time stays on the side it came from,
  // and one that keeps its time keeps its place, so a step between equal-time keys survives a vertical drag.
  template <typename Key>
  size_t moveKey(std::vector<Key>& keys, const size_t index, const float t)
  {
    if (index >= keys.size() || !std::isfinite(t) || clampTime(t) == keys[index].t)
    {
      return index;
    }

    Key key = keys[index];
    const bool later = clampTime(t) >= key.t;
    key.t = clampTime(t);
    keys.erase(keys.begin() + static_cast<std::ptrdiff_t>(index));

    const auto at = later
      ? std::upper_bound(keys.begin(), keys.end(), key.t, [](const float time, const Key& other)
        {
          return time < other.t;
        })
      : std::lower_bound(keys.begin(), keys.end(), key.t, [](const Key& other, const float time)
        {
          return other.t < time;
        });
    const size_t moved = static_cast<size_t>(at - keys.begin());
    keys.insert(at, key);

    return moved;
  }

  template <typename Key>
  bool removeKey(std::vector<Key>& keys, const size_t index)
  {
    if (index >= keys.size())
    {
      return false;
    }

    keys.erase(keys.begin() + static_cast<std::ptrdiff_t>(index));

    return true;
  }
}

#endif //PARTICLECURVEEDIT_H
