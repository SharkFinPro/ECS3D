#ifndef RENDERQUALITYSETTINGS_H
#define RENDERQUALITYSETTINGS_H

#include <array>
#include <string>

class SettingsStore;

// Per-user preferences for how much model and texture detail the renderer keeps. One choice covers the editor
// and the client, both read from the editor's settings file.
namespace renderQualitySettings {
  inline constexpr float minPixelError = 0.5f;
  inline constexpr float maxPixelError = 8.0f;
  inline constexpr int maxModelLevel = 3;

  // 0 is no limit. Nothing under 1024: thumbnail atlas pages are 1024 textures loaded the same way.
  inline constexpr std::array<int, 4> textureSizes { 0, 4096, 2048, 1024 };

  inline constexpr const char* levelOfDetailKey = "display.levelOfDetail";
  inline constexpr const char* pixelErrorKey = "display.levelOfDetailPixelError";
  inline constexpr const char* finestModelLevelKey = "display.finestModelLevel";
  inline constexpr const char* maxTextureSizeKey = "display.maxTextureSize";
  inline constexpr const char* compressTexturesKey = "display.compressTextures";

  struct RenderQuality {
    bool levelOfDetail = true;
    float pixelError = 1.0f;
    int finestModelLevel = 0;
    int maxTextureSize = 0;
    bool compressTextures = true;

    bool operator==(const RenderQuality&) const = default;
  };

  // To a tenth of a pixel, so that a dragged slider can land on a preset's value again.
  [[nodiscard]] float snapPixelError(float pixelError);

  // Every number into its range; a NaN or an unsupported texture size becomes the default.
  [[nodiscard]] RenderQuality clamp(RenderQuality values);

  [[nodiscard]] RenderQuality load(const SettingsStore& settings);
  void save(SettingsStore& settings, const RenderQuality& values);

  // One line for the startup log.
  [[nodiscard]] std::string describe(const RenderQuality& values);
}

#endif  // RENDERQUALITYSETTINGS_H
