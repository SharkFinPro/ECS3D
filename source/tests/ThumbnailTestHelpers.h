#ifndef THUMBNAILTESTHELPERS_H
#define THUMBNAILTESTHELPERS_H

#include <gtest/gtest.h>

#include "ThumbnailCell.h"
#include <condition_variable>
#include <cstdint>
#include <filesystem>
#include <mutex>
#include <random>
#include <string>
#include <system_error>

namespace thumbnailTest
{
  // Holds every thread that passes until the test opens it.
  class Gate
  {
  public:
    void pass()
    {
      std::unique_lock lock(m_mutex);
      ++m_arrived;
      m_changed.notify_all();
      m_changed.wait(lock, [this] { return m_open; });
    }

    void waitForArrivals(const int count)
    {
      std::unique_lock lock(m_mutex);
      m_changed.wait(lock, [this, count] { return m_arrived >= count; });
    }

    void open()
    {
      const std::lock_guard lock(m_mutex);
      m_open = true;
      m_changed.notify_all();
    }

  private:
    std::mutex m_mutex;
    std::condition_variable m_changed;
    int m_arrived = 0;
    bool m_open = false;
  };

  inline thumbnail::CellImage solidCell(const std::uint8_t red)
  {
    return { 1, 1, { red, 2, 3, 255 } };
  }

  class TempFolderTest : public testing::Test
  {
  protected:
    void SetUp() override
    {
      const auto* test = testing::UnitTest::GetInstance()->current_test_info();
      root = std::filesystem::temp_directory_path() /
             (std::string("ecs3d-atlas-") + test->name() + "-" + std::to_string(std::random_device{}()));
      std::filesystem::create_directories(root);
    }

    void TearDown() override
    {
      std::error_code error;
      std::filesystem::remove_all(root, error);
    }

    std::filesystem::path root;
  };
}

#endif //THUMBNAILTESTHELPERS_H
