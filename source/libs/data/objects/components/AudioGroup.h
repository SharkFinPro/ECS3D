#ifndef AUDIOGROUP_H
#define AUDIOGROUP_H

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string_view>

// The mix bus a sound plays on. The value is packed on the wire and the name is saved in files: append only.
enum class AudioGroup : std::uint8_t {
  music,
  effects,
  voice,
  ambience
};

inline constexpr std::array<std::string_view, 4> audioGroupNames{ "music", "effects", "voice", "ambience" };

inline constexpr std::size_t audioGroupCount = audioGroupNames.size();

[[nodiscard]] constexpr bool isAudioGroup(const AudioGroup group)
{
  return static_cast<std::size_t>(group) < audioGroupCount;
}

// Empty for a value that is not a group.
[[nodiscard]] constexpr std::string_view audioGroupName(const AudioGroup group)
{
  return isAudioGroup(group) ? audioGroupNames[static_cast<std::size_t>(group)] : std::string_view{};
}

[[nodiscard]] constexpr std::optional<AudioGroup> audioGroupFromName(const std::string_view name)
{
  for (std::size_t i = 0; i < audioGroupCount; ++i)
  {
    if (audioGroupNames[i] == name)
    {
      return static_cast<AudioGroup>(i);
    }
  }

  return std::nullopt;
}

#endif //AUDIOGROUP_H
