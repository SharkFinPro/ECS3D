#ifndef EDITORSCRIPTSETTINGS_H
#define EDITORSCRIPTSETTINGS_H

class SettingsStore;

// How the editor's spawned server compiles scripts.
namespace editorScriptSettings {
  inline constexpr bool defaultDebug = false;

  inline constexpr const char* debugKey = "editor.scripts.debug";

  [[nodiscard]] bool readDebug(const SettingsStore& settings);
  void writeDebug(SettingsStore& settings, bool debug);
}

#endif  // EDITORSCRIPTSETTINGS_H
