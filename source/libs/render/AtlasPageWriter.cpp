#include "AtlasPageWriter.h"
#include "ThumbnailAtlas.h"
#include <algorithm>
#include <atomic>
#include <cstddef>
#include <fstream>
#include <random>
#include <string>
#include <system_error>
#include <utility>

namespace thumbnail
{
  namespace
  {
    // A top-down 32-bit TGA, which stb_image reads with no decompression.
    std::vector<std::uint8_t> encodeTga(const std::vector<std::uint8_t>& rgba)
    {
      constexpr std::size_t headerBytes = 18;
      std::vector<std::uint8_t> file(headerBytes + rgba.size(), 0);
      file[2] = 2;
      file[12] = pageSide & 0xff;
      file[13] = pageSide >> 8;
      file[14] = pageSide & 0xff;
      file[15] = pageSide >> 8;
      file[16] = 32;
      file[17] = 0x28;

      for (std::size_t i = 0; i < rgba.size(); i += 4)
      {
        std::uint8_t* out = &file[headerBytes + i];
        out[0] = rgba[i + 2];
        out[1] = rgba[i + 1];
        out[2] = rgba[i];
        out[3] = rgba[i + 3];
      }

      return file;
    }

    // Unique across writers and programs sharing the folder.
    std::string pageFileName(const std::uint32_t page)
    {
      static const unsigned int process = std::random_device{}();
      static std::atomic<std::uint64_t> counter = 0;

      return "page-" + std::to_string(process) + "-" + std::to_string(page) + "-" + std::to_string(counter++) +
             ".tga";
    }
  }

  bool AtlasPageWriter::writeBytes(const std::filesystem::path& file, const std::vector<std::uint8_t>& bytes)
  {
    std::ofstream out(file, std::ios::binary | std::ios::trunc);
    out.write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
    out.close();

    return !out.fail();
  }

  AtlasPageWriter::AtlasPageWriter(std::filesystem::path folder, const std::chrono::milliseconds interval,
                                   WriteFile writeFile)
    : m_folder(std::move(folder)), m_writeFile(std::move(writeFile)), m_schedule(interval)
  {
    m_thread = std::thread([this] { run(); });
  }

  AtlasPageWriter::~AtlasPageWriter()
  {
    {
      const std::lock_guard lock(m_mutex);
      m_stopping = true;
    }
    m_work.notify_all();
    m_thread.join();

    for (const auto& file : m_files)
    {
      std::error_code ignored;
      std::filesystem::remove(file, ignored);
    }
  }

  std::uint64_t AtlasPageWriter::place(const std::uint32_t page, const std::uint32_t cell, CellImage image)
  {
    std::uint64_t ticket;
    {
      const std::lock_guard lock(m_mutex);
      ticket = ++m_ticket;
      m_placements.push_back({ page, cell, std::move(image), ticket });
      m_idle = false;
    }
    m_work.notify_one();

    return ticket;
  }

  void AtlasPageWriter::release(std::filesystem::path file)
  {
    {
      const std::lock_guard lock(m_mutex);
      m_released.push_back(std::move(file));
      m_idle = false;
    }
    m_work.notify_one();
  }

  std::vector<AtlasPageWriter::PageFile> AtlasPageWriter::collect()
  {
    const std::lock_guard lock(m_mutex);
    return std::exchange(m_done, {});
  }

  void AtlasPageWriter::waitUntilIdle()
  {
    std::unique_lock lock(m_mutex);
    m_idled.wait(lock, [this] { return m_idle; });
  }

  void AtlasPageWriter::waitForWork(std::unique_lock<std::mutex>& lock)
  {
    const auto hasWork = [this] { return m_stopping || !m_placements.empty() || !m_released.empty(); };
    const auto due = m_schedule.nextDue();
    if (due)
    {
      m_work.wait_until(lock, *due, hasWork);
      return;
    }

    if (!hasWork())
    {
      m_idle = true;
      m_idled.notify_all();
      m_work.wait(lock, hasWork);
    }
  }

  void AtlasPageWriter::run()
  {
    std::unique_lock lock(m_mutex);
    while (true)
    {
      waitForWork(lock);
      if (m_stopping)
      {
        return;
      }

      const auto placements = std::exchange(m_placements, {});
      const auto released = std::exchange(m_released, {});
      lock.unlock();

      try
      {
        compose(placements);
        remove(released);
        writeDuePage();
      }
      catch (...)
      {
        // Out of memory: this change is lost until the page changes again.
      }

      lock.lock();
    }
  }

  void AtlasPageWriter::compose(const std::vector<Placement>& placements)
  {
    for (const auto& placement : placements)
    {
      Canvas& canvas = m_canvases[placement.page];
      canvas.pixels.resize(std::size_t{pageSide} * pageSide * 4);
      if (composeCell(canvas.pixels, placement.cell, placement.image))
      {
        canvas.ticket = placement.ticket;
        canvas.failures = 0;
        m_schedule.markDirty(placement.page);
      }
    }
  }

  void AtlasPageWriter::remove(const std::vector<std::filesystem::path>& files)
  {
    for (const auto& file : files)
    {
      // Only files this writer made.
      if (m_files.erase(file) != 0)
      {
        std::error_code ignored;
        std::filesystem::remove(file, ignored);
      }
    }
  }

  void AtlasPageWriter::writeDuePage()
  {
    const auto page = m_schedule.takeDue(std::chrono::steady_clock::now());
    if (!page)
    {
      return;
    }

    Canvas& canvas = m_canvases[*page];
    std::error_code ignored;
    std::filesystem::create_directories(m_folder, ignored);

    const auto file = m_folder / pageFileName(*page);
    m_files.insert(file);
    bool written = false;
    try
    {
      written = m_writeFile(file, encodeTga(canvas.pixels));
    }
    catch (...)
    {
      written = false;
    }

    if (written)
    {
      publish({ *page, file, canvas.ticket });
      return;
    }

    remove({ file });
    if (++canvas.failures < writeAttempts)
    {
      m_schedule.markDirty(*page);
    }
  }

  void AtlasPageWriter::publish(PageFile written)
  {
    std::filesystem::path superseded;
    {
      const std::lock_guard lock(m_mutex);
      const auto old = std::find_if(m_done.begin(), m_done.end(),
                                    [&written](const PageFile& entry) { return entry.page == written.page; });
      if (old == m_done.end())
      {
        m_done.push_back(std::move(written));
        return;
      }

      // Nobody saw the older file, so nobody will release it.
      superseded = std::exchange(old->file, std::move(written.file));
      old->ticket = written.ticket;
    }

    remove({ superseded });
  }
}
