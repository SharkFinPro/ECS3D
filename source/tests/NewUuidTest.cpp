#include <gtest/gtest.h>

#include <NewUuid.h>
#include <NewUuidSeed.h>

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <random>
#include <set>
#include <sstream>
#include <string>
#include <thread>
#include <vector>

namespace {
  const std::filesystem::path sourceDir{ECS3D_SOURCE_DIR};

  constexpr const char* helperFile = "source/libs/data/NewUuid.cpp";
  // These derive stable ids from names, so they are not sources of new ids.
  const std::set<std::string> nameIdFiles{ "source/libs/data/assets/AnimationAssets.cpp",
                                           "source/libs/data/assets/ScriptClassAssets.cpp",
                                           "source/libs/data/objects/ObjectManager.cpp" };

  bool isCppSource(const std::filesystem::path& path)
  {
    const auto extension = path.extension();
    return extension == ".cpp" || extension == ".h" || extension == ".hpp" || extension == ".inl";
  }

  std::string sourceText(const std::filesystem::path& path)
  {
    std::ifstream file(path, std::ios::binary);
    EXPECT_TRUE(file.is_open()) << "cannot open " << path.generic_string();
    std::ostringstream text;
    text << file.rdbuf();
    return text.str();
  }

  // Returns firstWord once, then counts up from rest.
  struct FakeDevice {
    std::uint32_t firstWord = 1;
    std::uint32_t rest = 2;
    std::size_t draws = 0;

    std::uint32_t operator()()
    {
      return draws++ == 0 ? firstWord : rest++;
    }
  };

  struct GeneratorScan {
    std::size_t visited = 0;
    std::set<std::string> generatorUsers;
  };

  GeneratorScan scanForUuidGenerators()
  {
    GeneratorScan scan;
    for (const auto* folder : { "source/libs", "source/apps" })
    {
      for (const auto& entry : std::filesystem::recursive_directory_iterator(sourceDir / folder))
      {
        if (!entry.is_regular_file() || !isCppSource(entry.path()))
        {
          continue;
        }
        ++scan.visited;

        const auto text = sourceText(entry.path());
        const auto name = entry.path().lexically_relative(sourceDir).generic_string();
        const bool usesNameGenerator = text.find("uuid_name_generator") != std::string::npos;
        if (text.find("uuid_random_generator") != std::string::npos ||
            text.find("uuid_system_generator") != std::string::npos || (usesNameGenerator && !nameIdFiles.contains(name)))
        {
          scan.generatorUsers.insert(name);
        }
      }
    }
    return scan;
  }
}

TEST(NewUuidTest, SeedingDrawsEveryStateWordFromTheDevice)
{
  FakeDevice device;
  const auto engine = seededEngine(device);

  EXPECT_EQ(device.draws, std::mt19937::state_size);
  EXPECT_NE(engine, std::mt19937{});
}

TEST(NewUuidTest, DevicesAgreeingOnlyOnTheFirstWordSeedDifferentEngines)
{
  FakeDevice first{ .firstWord = 7, .rest = 100 };
  FakeDevice second{ .firstWord = 7, .rest = 200 };
  FakeDevice same{ .firstWord = 7, .rest = 100 };

  const auto engine = seededEngine(first);

  EXPECT_EQ(engine, seededEngine(same));
  EXPECT_NE(engine, seededEngine(second));
}

TEST(NewUuidTest, IdsAreUniqueRandomUuids)
{
  std::set<uuids::uuid> ids;
  for (int i = 0; i < 10000; ++i)
  {
    const auto id = newUuid();
    EXPECT_EQ(id.version(), uuids::uuid_version::random_number_based);
    EXPECT_EQ(id.variant(), uuids::uuid_variant::rfc);
    EXPECT_TRUE(ids.insert(id).second);
  }
}

TEST(NewUuidTest, ThreadsNeverShareAnId)
{
  constexpr std::size_t threadCount = 8;
  constexpr std::size_t idsPerThread = 2000;

  std::vector<std::vector<uuids::uuid>> perThread(threadCount);
  std::vector<std::thread> threads;
  for (auto& ids : perThread)
  {
    threads.emplace_back([&ids] {
      for (std::size_t i = 0; i < idsPerThread; ++i)
      {
        ids.push_back(newUuid());
      }
    });
  }
  for (auto& thread : threads)
  {
    thread.join();
  }

  std::set<uuids::uuid> unique;
  for (const auto& ids : perThread)
  {
    unique.insert(ids.begin(), ids.end());
  }
  EXPECT_EQ(unique.size(), threadCount * idsPerThread);
}

TEST(NewUuidTest, OnlyTheHelperCreatesUuidGenerators)
{
  const auto scan = scanForUuidGenerators();

  EXPECT_GT(scan.visited, 200u);
  EXPECT_EQ(scan.generatorUsers, std::set<std::string>{ helperFile })
    << "create new ids with newUuid() so their engine is fully seeded";
}
