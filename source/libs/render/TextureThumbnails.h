#ifndef TEXTURETHUMBNAILS_H
#define TEXTURETHUMBNAILS_H

#include "AtlasPageWriter.h"
#include "ThumbnailAtlas.h"
#include "ThumbnailStore.h"
#include "ThumbnailWorker.h"
#include <chrono>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

// The small pictures of textures and models on the Assets panel's tiles and in asset slots. Thumbnails are made and
// packed into atlas pages off the UI thread, and only the pages become textures. All calls belong to the UI thread.
// Each frame: sync(), beginFrame(), tile() for every asset picture on screen, endFrame().
class TextureThumbnails
{
public:
  // The only engine work: turning a page file into a texture (a handle, 0 on failure, or it may throw), giving it
  // back, and naming the id ImGui draws it by. The engine can swap a texture's image, so that id (0 for none) holds
  // for one frame. A released texture is not drawn after the frame it is released in.
  struct PageLoader
  {
    std::function<std::uint64_t(const std::filesystem::path&)> load;
    std::function<void(std::uint64_t)> release;
    std::function<std::uint64_t(std::uint64_t)> drawnId;
  };

  struct Tile
  {
    std::uint64_t texture = 0;  // for this frame only
    thumbnail::UvRect uv;
    float aspect = 1.0f;  // width over height
  };

  // How many times in a row a page that fails to load has its thumbnails placed again.
  static constexpr int pageLoadRetries = 3;

  // folder holds the thumbnail cache and, under sessions/, this run's page files. If it cannot be used, that is
  // logged and tile() never returns a picture. decoder is the ThumbnailStore's.
  TextureThumbnails(const std::filesystem::path& folder, PageLoader loader,
                    std::chrono::milliseconds writeInterval = thumbnail::AtlasPageWriter::defaultInterval,
                    ThumbnailStore::Decoder decoder = {});

  // Waits for the thumbnails being made, then releases the pages and removes this run's page files.
  ~TextureThumbnails();

  TextureThumbnails(const TextureThumbnails&) = delete;
  TextureThumbnails& operator=(const TextureThumbnails&) = delete;

  // Starts over when the project root or the asset cache's reset count differs from the last call.
  void sync(const std::filesystem::path& projectRoot, std::uint64_t resetCount);

  // Forgets every asset for which keep(id, recordPath) is false.
  void retain(const std::function<bool(const std::string&, const std::string&)>& keep);

  // Takes in finished work and loads at most one page.
  void beginFrame();

  // Nullopt until the asset's picture is on a loaded page.
  [[nodiscard]] std::optional<Tile> tile(const std::string& id, const std::string& recordPath);

  // Queues what tile() could not show, and drops queued work for tiles that are no longer asked for.
  void endFrame();

  // Blocks until the background work is done.
  void waitUntilIdle();

private:
  struct Entry
  {
    std::string recordPath;
    std::uint64_t ticket = 0;  // 0 until its picture is placed in the atlas
  };

  struct Page
  {
    std::uint64_t texture = 0;
    std::uint64_t ticket = 0;
  };

  void start(const std::filesystem::path& folder, std::chrono::milliseconds writeInterval,
             ThumbnailStore::Decoder decoder);
  void reset();
  void placeFinished();
  void loadOnePage();
  // Has the thumbnails the loaded page does not show placed again, which writes the page anew.
  void retryPage(std::uint32_t page);
  void keepSessionAlive();

  PageLoader m_loader;
  std::filesystem::path m_session;
  std::chrono::steady_clock::time_point m_touched;

  // In this order, so the worker stops before the store it reads through goes away.
  std::unique_ptr<ThumbnailStore> m_store;
  std::unique_ptr<thumbnail::AtlasPageWriter> m_writer;
  std::unique_ptr<thumbnail::ThumbnailWorker> m_worker;

  thumbnail::ThumbnailAtlas m_atlas;
  std::unordered_map<std::string, Entry> m_entries;
  std::map<std::uint32_t, Page> m_pages;
  std::map<std::uint32_t, thumbnail::AtlasPageWriter::PageFile> m_pending;
  std::vector<std::pair<std::string, std::filesystem::path>> m_wanted;
  std::map<std::uint32_t, int> m_loadFailures;  // failed loads of a page since its last good one

  std::filesystem::path m_projectRoot;
  std::uint64_t m_resetCount = 0;
  bool m_loggedLoadFailure = false;
};

#endif //TEXTURETHUMBNAILS_H
