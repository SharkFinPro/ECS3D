#include "TextureThumbnails.h"
#include <Log.h>
#include <ProjectPaths.h>
#include <atomic>
#include <exception>
#include <random>
#include <string_view>
#include <system_error>
#include <unordered_set>

namespace
{
  constexpr std::string_view sessionPrefix = "session-";
  constexpr std::size_t sessionDigits = 16;
  constexpr std::chrono::hours staleAge{ 24 };
  constexpr std::chrono::hours touchInterval{ 1 };

  std::string newSessionName()
  {
    std::random_device random;
    std::string name(sessionPrefix);
    for (std::size_t i = 0; i < sessionDigits; ++i)
    {
      name += "0123456789abcdef"[random() % 16];
    }

    return name;
  }

  bool isSessionName(const std::string& name)
  {
    return name.size() == sessionPrefix.size() + sessionDigits && name.starts_with(sessionPrefix) &&
           name.find_first_not_of("0123456789abcdef", sessionPrefix.size()) == std::string::npos;
  }

  // Folders left by runs that did not end cleanly. A running editor keeps its own recent.
  void removeStaleSessions(const std::filesystem::path& sessions)
  {
    const auto oldest = std::filesystem::file_time_type::clock::now() - staleAge;
    std::vector<std::filesystem::path> stale;
    std::error_code error;
    for (std::filesystem::directory_iterator it(sessions, error), end; !error && it != end; it.increment(error))
    {
      std::error_code timeError;
      const auto used = it->last_write_time(timeError);
      if (!timeError && used < oldest && isSessionName(pathToUtf8(it->path().filename())))
      {
        stale.push_back(it->path());
      }
    }

    for (const auto& folder : stale)
    {
      std::filesystem::remove_all(folder, error);
    }
  }
}

TextureThumbnails::TextureThumbnails(const std::filesystem::path& folder, PageLoader loader,
                                     const std::chrono::milliseconds writeInterval, ThumbnailStore::Decoder decoder)
  : m_loader(std::move(loader)), m_touched(std::chrono::steady_clock::now())
{
  try
  {
    start(folder, writeInterval, std::move(decoder));
  }
  catch (const std::exception& e)
  {
    m_worker.reset();

    Log::warn(LogCategory::editor, std::string("Asset thumbnails are off, tiles show icons: ") + e.what());
  }
}

void TextureThumbnails::start(const std::filesystem::path& folder, const std::chrono::milliseconds writeInterval,
                              ThumbnailStore::Decoder decoder)
{
  const auto sessions = folder / "sessions";
  removeStaleSessions(sessions);

  const auto session = sessions / newSessionName();
  std::filesystem::create_directories(session);
  m_session = session;

  m_store = std::make_unique<ThumbnailStore>(folder, ThumbnailStore::defaultMaxBytes, std::move(decoder));

  const auto logged = std::make_shared<std::atomic_flag>();
  m_writer = std::make_unique<thumbnail::AtlasPageWriter>(m_session, writeInterval,
    [logged](const std::filesystem::path& file, const std::vector<std::uint8_t>& bytes) {
      const bool written = thumbnail::AtlasPageWriter::writeBytes(file, bytes);
      if (!written && !logged->test_and_set())
      {
        Log::warn(LogCategory::editor, "Could not write a thumbnail page, so some tiles show icons");
      }
      return written;
    });

  m_worker = std::make_unique<thumbnail::ThumbnailWorker>(
    [store = m_store.get()](const std::filesystem::path& file) { return store->load(file); });
}

TextureThumbnails::~TextureThumbnails()
{
  m_worker.reset();
  m_writer.reset();

  for (const auto& [index, page] : m_pages)
  {
    m_loader.release(page.texture);
  }

  if (!m_session.empty())
  {
    std::error_code ignored;
    std::filesystem::remove_all(m_session, ignored);
  }
}

void TextureThumbnails::sync(const std::filesystem::path& projectRoot, const std::uint64_t resetCount)
{
  if (projectRoot == m_projectRoot && resetCount == m_resetCount)
  {
    return;
  }

  m_projectRoot = projectRoot;
  m_resetCount = resetCount;
  reset();
}

void TextureThumbnails::reset()
{
  if (!m_worker)
  {
    return;
  }

  m_worker->cancelAll();
  m_atlas.clear();
  m_entries.clear();
  m_wanted.clear();
  m_loadFailures.clear();

  for (const auto& [index, page] : m_pages)
  {
    m_loader.release(page.texture);
  }
  m_pages.clear();
}

void TextureThumbnails::retain(const std::function<bool(const std::string&, const std::string&)>& keep)
{
  std::erase_if(m_entries, [&](const auto& entry) {
    const auto& [id, value] = entry;
    if (keep(id, value.recordPath))
    {
      return false;
    }

    m_worker->cancel(id);
    m_atlas.release(id);
    return true;
  });
}

void TextureThumbnails::beginFrame()
{
  if (!m_worker)
  {
    return;
  }

  keepSessionAlive();

  // Before placing, so a page is never loaded in the frame its thumbnails were placed.
  for (auto& written : m_writer->collect())
  {
    if (const auto old = m_pending.find(written.page); old != m_pending.end())
    {
      m_writer->release(old->second.file);
    }
    m_pending[written.page] = std::move(written);
  }

  placeFinished();
  loadOnePage();
}

void TextureThumbnails::placeFinished()
{
  for (auto& result : m_worker->collect())
  {
    const auto entry = m_entries.find(result.id);
    if (entry == m_entries.end() || !result.image)
    {
      continue;
    }

    if (const auto slot = m_atlas.assign(result.id, result.image->width, result.image->height))
    {
      entry->second.ticket = m_writer->place(slot->page, slot->cell, std::move(*result.image));
    }
  }
}

void TextureThumbnails::loadOnePage()
{
  if (m_pending.empty())
  {
    return;
  }

  const auto written = m_pending.begin()->second;
  m_pending.erase(m_pending.begin());

  std::uint64_t texture = 0;
  try
  {
    texture = m_loader.load(written.file);
  }
  catch (const std::exception& e)
  {
    if (!m_loggedLoadFailure)
    {
      m_loggedLoadFailure = true;
      Log::warn(LogCategory::editor, std::string("Could not load a thumbnail page: ") + e.what());
    }
  }

  // Loading reads the whole file, so it is finished with either way.
  m_writer->release(written.file);

  if (texture == 0)
  {
    retryPage(written.page);
    return;
  }

  m_loadFailures.erase(written.page);

  Page& page = m_pages[written.page];
  if (page.texture != 0)
  {
    m_loader.release(page.texture);
  }
  page = { texture, written.ticket };
}

void TextureThumbnails::retryPage(const std::uint32_t page)
{
  if (++m_loadFailures[page] > pageLoadRetries)
  {
    return;
  }

  const auto loaded = m_pages.find(page);
  const std::uint64_t shown = loaded == m_pages.end() ? 0 : loaded->second.ticket;
  for (auto& [id, entry] : m_entries)
  {
    if (const auto slot = m_atlas.find(id); slot && slot->page == page && entry.ticket > shown)
    {
      entry.ticket = 0;
    }
  }
}

void TextureThumbnails::keepSessionAlive()
{
  const auto now = std::chrono::steady_clock::now();
  if (now - m_touched < touchInterval)
  {
    return;
  }

  m_touched = now;
  std::error_code ignored;
  std::filesystem::last_write_time(m_session, std::filesystem::file_time_type::clock::now(), ignored);
}

std::optional<TextureThumbnails::Tile> TextureThumbnails::tile(const std::string& id, const std::string& recordPath)
{
  if (!m_worker)
  {
    return std::nullopt;
  }

  Entry& entry = m_entries.try_emplace(id, Entry{ recordPath }).first->second;
  if (entry.ticket == 0)
  {
    // Resolved as GpuAssetCache resolves it, and again each frame in case the project's copy appears.
    if (const auto file = resolveAssetPath(m_projectRoot, recordPath))
    {
      m_wanted.emplace_back(id, *file);
    }

    return std::nullopt;
  }

  const auto slot = m_atlas.find(id);
  if (!slot)
  {
    return std::nullopt;
  }

  // An older page holds nothing, or another asset's picture, in this cell.
  const auto page = m_pages.find(slot->page);
  if (page == m_pages.end() || page->second.ticket < entry.ticket)
  {
    return std::nullopt;
  }

  const auto texture = m_loader.drawnId(page->second.texture);
  if (texture == 0)
  {
    return std::nullopt;
  }

  return Tile{ texture, thumbnail::uvRect(*slot),
               static_cast<float>(slot->width) / static_cast<float>(slot->height) };
}

void TextureThumbnails::endFrame()
{
  if (!m_worker)
  {
    return;
  }

  std::unordered_set<std::string> wanted;
  for (const auto& [id, file] : m_wanted)
  {
    wanted.insert(id);
  }
  m_worker->keepOnly(wanted);

  // The worker takes the newest first, so the last tile is asked for first and the top one is made first.
  for (auto request = m_wanted.rbegin(); request != m_wanted.rend(); ++request)
  {
    m_worker->request(request->first, request->second);
  }
  m_wanted.clear();
}

void TextureThumbnails::waitUntilIdle()
{
  if (m_worker)
  {
    m_worker->waitUntilIdle();
    m_writer->waitUntilIdle();
  }
}
