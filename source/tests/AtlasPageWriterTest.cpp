#include <gtest/gtest.h>

#include "AtlasPageWriter.h"
#include "ThumbnailAtlas.h"
#include "ThumbnailTestHelpers.h"
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <new>
#include <vector>

using namespace thumbnail;
using namespace thumbnailTest;

namespace
{
  class AtlasPageWriterTest : public TempFolderTest
  {
  };

  std::vector<std::uint8_t> fileBytes(const std::filesystem::path& file)
  {
    std::ifstream in(file, std::ios::binary);
    return { std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>() };
  }

  // The red of the first image texel of a cell in a written page (TGA stores blue first).
  std::uint8_t redInCell(const std::vector<std::uint8_t>& tga, const std::uint32_t cell)
  {
    const std::size_t x = cell * cellStride + cellGutter;
    return tga[18 + (cellGutter * std::size_t{pageSide} + x) * 4 + 2];
  }

}

TEST_F(AtlasPageWriterTest, ChangesMadeDuringAWriteGoIntoOneMoreFile)
{
  Gate gate;
  int writes = 0;
  const auto write = [&](const std::filesystem::path& file, const std::vector<std::uint8_t>& bytes)
  {
    ++writes;
    gate.pass();
    return AtlasPageWriter::writeBytes(file, bytes);
  };

  std::filesystem::path first;
  std::filesystem::path second;
  {
    AtlasPageWriter writer(root, std::chrono::milliseconds(0), write);
    writer.place(0, 0, solidCell(10));
    gate.waitForArrivals(1);

    writer.place(0, 1, solidCell(20));
    const auto last = writer.place(0, 2, solidCell(30));
    EXPECT_TRUE(writer.collect().empty());

    gate.open();
    writer.waitUntilIdle();
    EXPECT_EQ(writes, 2);

    const auto pages = writer.collect();
    ASSERT_EQ(pages.size(), 1u);
    EXPECT_EQ(pages[0].ticket, last);
    second = pages[0].file;
    const auto tga = fileBytes(second);
    ASSERT_EQ(tga.size(), 18u + std::size_t{pageSide} * pageSide * 4);
    EXPECT_EQ(redInCell(tga, 0), 10);
    EXPECT_EQ(redInCell(tga, 1), 20);
    EXPECT_EQ(redInCell(tga, 2), 30);

    // The first file was never collected, so only the second is left.
    EXPECT_EQ(std::distance(std::filesystem::directory_iterator(root), {}), 1);

    writer.place(0, 0, solidCell(40));
    writer.waitUntilIdle();
    const auto next = writer.collect();
    ASSERT_EQ(next.size(), 1u);
    first = next[0].file;
    EXPECT_NE(first, second);
    EXPECT_TRUE(std::filesystem::exists(second));

    writer.release(second);
    writer.waitUntilIdle();
    EXPECT_FALSE(std::filesystem::exists(second));
    EXPECT_TRUE(std::filesystem::exists(first));
  }

  EXPECT_FALSE(std::filesystem::exists(first));
}

TEST_F(AtlasPageWriterTest, AFailingWriteIsRetriedAFewTimesThenLeft)
{
  int writes = 0;
  bool fail = true;
  AtlasPageWriter writer(root, std::chrono::milliseconds(0),
                         [&](const std::filesystem::path& file, const std::vector<std::uint8_t>& bytes)
                         {
                           ++writes;
                           if (fail)
                           {
                             throw std::bad_alloc();
                           }
                           return AtlasPageWriter::writeBytes(file, bytes);
                         });

  writer.place(0, 0, solidCell(10));
  writer.waitUntilIdle();
  EXPECT_EQ(writes, AtlasPageWriter::writeAttempts);
  EXPECT_TRUE(writer.collect().empty());

  fail = false;
  writer.place(0, 1, solidCell(20));
  writer.waitUntilIdle();
  const auto pages = writer.collect();
  ASSERT_EQ(pages.size(), 1u);
  EXPECT_EQ(redInCell(fileBytes(pages[0].file), 0), 10);
}
