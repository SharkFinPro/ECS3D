#ifndef ATLASPAGEWRITER_H
#define ATLASPAGEWRITER_H

#include "AtlasPageSchedule.h"
#include "ThumbnailCell.h"
#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <map>
#include <mutex>
#include <set>
#include <thread>
#include <vector>

namespace thumbnail
{
  // Composes atlas pages and writes them as uncompressed TGA files on its own thread. Every write is a new
  // file, so one being loaded is never overwritten. The public calls belong to one thread (the UI's) and only
  // ever take a lock that is not held while composing or touching files.
  class AtlasPageWriter
  {
  public:
    using WriteFile = std::function<bool(const std::filesystem::path&, const std::vector<std::uint8_t>&)>;

    struct PageFile
    {
      std::uint32_t page = 0;
      std::filesystem::path file;
      std::uint64_t ticket = 0;  // the file holds every placement of this page up to this ticket
    };

    static constexpr std::chrono::milliseconds defaultInterval{250};
    static constexpr int writeAttempts = 3;

    static bool writeBytes(const std::filesystem::path& file, const std::vector<std::uint8_t>& bytes);

    explicit AtlasPageWriter(std::filesystem::path folder, std::chrono::milliseconds interval = defaultInterval,
                             WriteFile writeFile = writeBytes);

    // Drops unwritten changes, waits for a write in progress and removes every file still there.
    ~AtlasPageWriter();

    AtlasPageWriter(const AtlasPageWriter&) = delete;
    AtlasPageWriter& operator=(const AtlasPageWriter&) = delete;

    // Returns a ticket that grows with every call.
    std::uint64_t place(std::uint32_t page, std::uint32_t cell, CellImage image);

    // Removes a collected file that is no longer needed.
    void release(std::filesystem::path file);

    // The newest file of each page written since the last call.
    [[nodiscard]] std::vector<PageFile> collect();

    // Blocks until every change has been written or given up on.
    void waitUntilIdle();

  private:
    struct Placement
    {
      std::uint32_t page;
      std::uint32_t cell;
      CellImage image;
      std::uint64_t ticket;
    };

    struct Canvas
    {
      std::vector<std::uint8_t> pixels;
      std::uint64_t ticket = 0;
      int failures = 0;
    };

    void run();
    void waitForWork(std::unique_lock<std::mutex>& lock);
    void compose(const std::vector<Placement>& placements);
    void remove(const std::vector<std::filesystem::path>& files);
    void writeDuePage();
    void publish(PageFile written);

    std::filesystem::path m_folder;
    WriteFile m_writeFile;

    // Only the writer thread touches these until it has been joined.
    AtlasPageSchedule m_schedule;
    std::map<std::uint32_t, Canvas> m_canvases;
    std::set<std::filesystem::path> m_files;

    std::mutex m_mutex;
    std::condition_variable m_work;
    std::condition_variable m_idled;
    std::vector<Placement> m_placements;
    std::vector<std::filesystem::path> m_released;
    std::vector<PageFile> m_done;
    std::uint64_t m_ticket = 0;
    bool m_idle = true;
    bool m_stopping = false;

    std::thread m_thread;
  };
}

#endif //ATLASPAGEWRITER_H
