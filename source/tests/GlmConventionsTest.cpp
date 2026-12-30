#include <gtest/gtest.h>

#include <cstddef>
#include <filesystem>
#include <fstream>
#include <regex>
#include <string>
#include <vector>

namespace {
  // VulkanEngine publicly defines GLM_FORCE_DEPTH_ZERO_TO_ONE and the headless libraries do not all, so an inline GLM
  // function reading that define (or the handedness one) has two bodies in one program and the linker keeps either.
  // Name both in the call instead: the math here is right-handed with depth 0 to 1 (perspectiveRH_ZO, lookAtRH).
  const std::regex dependentCall(
    R"(glm::((perspective|perspectiveFov|ortho|frustum|infinitePerspective)(RH|LH|ZO|NO)?)"
    R"(|tweakedInfinitePerspective|project|unProject|lookAt|quatLookAt)\s*(<[^()]*>)?\s*\()");

  bool callsDefineDependentGlm(const std::string& line)
  {
    return line.find("glm::") != std::string::npos && std::regex_search(line, dependentCall);
  }

  struct Scan {
    std::size_t files = 0;
    std::vector<std::string> offenders;
  };

  void scanFile(const std::filesystem::path& path, Scan& scan)
  {
    std::ifstream file(path);
    EXPECT_TRUE(file.is_open()) << "cannot open " << path.generic_string();
    ++scan.files;

    std::string line;
    for (int number = 1; std::getline(file, line); ++number)
    {
      if (callsDefineDependentGlm(line))
      {
        scan.offenders.push_back(path.generic_string() + ":" + std::to_string(number) + ": " + line);
      }
    }
  }

  Scan scanSources()
  {
    Scan scan;
    for (const auto* folder : { "libs", "apps", "tests" })
    {
      const auto root = std::filesystem::path(ECS3D_SOURCE_DIR) / "source" / folder;
      for (const auto& entry : std::filesystem::recursive_directory_iterator(root))
      {
        const auto extension = entry.path().extension();
        const bool isSource = extension == ".cpp" || extension == ".h";
        // This file spells out the calls it rejects.
        if (entry.is_regular_file() && isSource && entry.path().filename() != "GlmConventionsTest.cpp")
        {
          scanFile(entry.path(), scan);
        }
      }
    }
    return scan;
  }
}

TEST(GlmConventionsTest, TellsDefineDependentCallsFromExplicitOnes)
{
  for (const auto* call : { "glm::perspective(a, b, c, d)", "glm::perspectiveZO (a)", "glm::orthoRH(a)",
         "glm::frustum(a)", "glm::infinitePerspective(a)", "glm::project(a)", "glm::unProject<float>(a)",
         "glm::lookAt(a, b, c)" })
  {
    EXPECT_TRUE(callsDefineDependentGlm(call)) << call;
  }

  for (const auto* call : { "glm::perspectiveRH_ZO(a)", "glm::orthoRH_ZO(a)", "glm::lookAtRH(a, b, c)",
         "glm::projectZO(a)", "glm::unProjectZO(a)", "gizmo::project(view, world)", "glm::pickMatrix(a)" })
  {
    EXPECT_FALSE(callsDefineDependentGlm(call)) << call;
  }
}

TEST(GlmConventionsTest, NoSourceCallsADefineDependentGlmFunction)
{
  const auto scan = scanSources();

  EXPECT_GT(scan.files, 100u);
  for (const auto& offender : scan.offenders)
  {
    ADD_FAILURE() << offender;
  }
}
