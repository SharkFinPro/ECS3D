#ifndef TEXTUREPREVIEW_H
#define TEXTUREPREVIEW_H

#include "TextureThumbnails.h"
#include <chrono>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <optional>
#include <string>

// The one full-size texture a preview may hold. It loads only once the same source has been shown for restDelay,
// so clicking through textures loads none of them. All calls belong to the UI thread. Each frame: show() while the
// preview is on screen, then endFrame().
class TexturePreview
{
public:
  using Clock = std::chrono::steady_clock;

  static constexpr std::chrono::milliseconds restDelay{ 200 };

  // A held copy is released when any of these changes.
  struct Source
  {
    std::string id;
    std::filesystem::path file;
    std::filesystem::path projectRoot;
    std::uint64_t resetCount = 0;

    [[nodiscard]] bool operator==(const Source&) const = default;
  };

  explicit TexturePreview(TextureThumbnails::PageLoader loader,
                          std::function<Clock::time_point()> now = &Clock::now);

  ~TexturePreview();

  TexturePreview(const TexturePreview&) = delete;
  TexturePreview& operator=(const TexturePreview&) = delete;

  // The full-size texture to draw this frame, or 0 while there is none. sceneTexture is the copy the scene already
  // uses, or 0: it is drawn instead of a copy of this class's own, and is never released here.
  [[nodiscard]] std::uint64_t show(const Source& source, std::uint64_t sceneTexture);

  // Releases the copy if show() was not called since the last endFrame().
  void endFrame();

private:
  void loadCopy();
  void releaseCopy();

  TextureThumbnails::PageLoader m_loader;
  std::function<Clock::time_point()> m_now;

  std::optional<Source> m_source;
  Clock::time_point m_since;
  std::uint64_t m_copy = 0;
  bool m_failed = false;
  bool m_shown = false;
};

#endif //TEXTUREPREVIEW_H
