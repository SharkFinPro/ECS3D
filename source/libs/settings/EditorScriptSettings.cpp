#include "EditorScriptSettings.h"
#include "SettingsStore.h"

namespace editorScriptSettings {
  bool readDebug(const SettingsStore& settings)
  {
    return settings.get<bool>(debugKey, defaultDebug);
  }

  void writeDebug(SettingsStore& settings, const bool debug)
  {
    settings.set(debugKey, debug);
  }
}
