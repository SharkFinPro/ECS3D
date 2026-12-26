#ifndef AUDIOSETTINGS_H
#define AUDIOSETTINGS_H

class SettingsStore;

// Per-user sound volumes. A group is heard at the master volume times its own.
namespace audioSettings {
  inline constexpr float minVolume = 0.0f;
  inline constexpr float maxVolume = 1.0f;

  struct Volumes {
    float master = 1.0f;
    float music = 1.0f;
    float effects = 1.0f;
    float voice = 1.0f;
    float ambience = 1.0f;

    bool operator==(const Volumes&) const = default;
  };

  struct Keys {
    const char* master;
    const char* music;
    const char* effects;
    const char* voice;
    const char* ambience;
  };

  inline constexpr Keys clientKeys {
    "client.audio.master", "client.audio.music", "client.audio.effects", "client.audio.voice",
    "client.audio.ambience"
  };

  inline constexpr Keys editorKeys {
    "editor.audio.master", "editor.audio.music", "editor.audio.effects", "editor.audio.voice",
    "editor.audio.ambience"
  };

  // Every volume into its range; a non-finite one becomes the default.
  [[nodiscard]] Volumes clamp(Volumes values);

  [[nodiscard]] Volumes load(const SettingsStore& settings, const Keys& keys);
  void save(SettingsStore& settings, const Keys& keys, const Volumes& values);
}

#endif  // AUDIOSETTINGS_H
