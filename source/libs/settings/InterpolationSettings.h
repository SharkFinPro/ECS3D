#ifndef INTERPOLATIONSETTINGS_H
#define INTERPOLATIONSETTINGS_H

class SettingsStore;

// How far behind the server a view draws replicated transforms, in milliseconds; 0 applies updates on arrival.
namespace interpolationSettings {
  inline constexpr int defaultDelayMs = 60;
  inline constexpr int minDelayMs = 0;
  inline constexpr int maxDelayMs = 250;

  inline constexpr const char* clientDelayKey = "client.network.interpolationDelayMs";
  inline constexpr const char* editorDelayKey = "editor.network.interpolationDelayMs";

  // Clamped on read as well as on write, so a hand-edited file cannot ask for an out-of-range delay.
  [[nodiscard]] int readDelayMs(const SettingsStore& settings, const char* key);
  void writeDelayMs(SettingsStore& settings, const char* key, int milliseconds);
}

#endif  // INTERPOLATIONSETTINGS_H
