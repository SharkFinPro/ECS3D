#include <gtest/gtest.h>

#include "DefaultProject.h"
#include "ProjectCheckerFixtures.h"

#include <nlohmann/json.hpp>
#include <filesystem>

namespace {
  using namespace projectCheckerFixtures;
}

TEST(ProjectCheckerLong, EveryShippedProjectChecksClean)
{
  int checked = 0;
  for (const auto& entry : std::filesystem::directory_iterator(sourceDir / "templates"))
  {
    if (!entry.is_directory())
    {
      continue;
    }

    const auto problems = check(json::parse(readText(entry.path() / "project.ecs3d")));
    EXPECT_TRUE(problems.empty()) << entry.path().filename().string() << "\n" << describe(problems);
    ++checked;
  }

  EXPECT_GE(checked, 4);

  // Through text, as a saved file is: parsing gives the number types a reader sees.
  const auto generated = check(json::parse(buildDefaultProject().dump()));
  EXPECT_TRUE(generated.empty()) << describe(generated);
}
