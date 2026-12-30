#include <gtest/gtest.h>

#include <algorithm>
#include <cstddef>
#include <filesystem>
#include <fstream>
#include <regex>
#include <sstream>
#include <string>
#include <vector>

namespace {
  // VulkanEngine publicly defines GLM_FORCE_DEPTH_ZERO_TO_ONE and the headless libraries do not all, so an inline GLM
  // function reading that define (or the handedness one) has two bodies in one program and the linker keeps either.
  // Name both in the call instead: the math here is right-handed with depth 0 to 1 (perspectiveRH_ZO, lookAtRH).
  const std::string dependentName =
    R"(((perspective|perspectiveFov|ortho|frustum|infinitePerspective)(RH|LH|ZO|NO)?)"
    R"(|tweakedInfinitePerspective|project|unProject|lookAt|quatLookAt))";

  // A bare call that argument-dependent lookup finds, such as lookAt(glmVector, ...), is not seen.
  const std::regex dependentUse("glm::" + dependentName + R"(\s*(<[^()]*>)?\s*\(|using\s+namespace\s+(::)?glm\b)"
    + R"(|using\s+(::)?glm::)" + dependentName + R"(\s*[;,])");

  // The 1-based line each rejected use starts on. The whole text is searched, so a call may span lines.
  std::vector<std::size_t> dependentGlmLines(const std::string& text)
  {
    std::vector<std::size_t> lines;
    for (auto it = std::sregex_iterator(text.begin(), text.end(), dependentUse); it != std::sregex_iterator(); ++it)
    {
      const auto newlines = std::count(text.begin(), text.begin() + it->position(), '\n');
      lines.push_back(static_cast<std::size_t>(newlines) + 1);
    }
    return lines;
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

    std::ostringstream contents;
    contents << file.rdbuf();
    const auto text = contents.str();
    if (text.find("glm") == std::string::npos)
    {
      return;
    }

    for (const auto line : dependentGlmLines(text))
    {
      scan.offenders.push_back(path.generic_string() + ":" + std::to_string(line));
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
         "glm::lookAt(a, b, c)", "glm::perspective\n  (a)", "using namespace glm;", "using glm::lookAt;",
         "using ::glm::perspective;" })
  {
    EXPECT_FALSE(dependentGlmLines(call).empty()) << call;
  }

  for (const auto* call : { "glm::perspectiveRH_ZO(a)", "glm::orthoRH_ZO(a)", "glm::lookAtRH(a, b, c)",
         "glm::projectZO(a)", "glm::unProjectZO(a)", "gizmo::project(view, world)", "glm::pickMatrix(a)",
         "using glm::vec3;", "using glm::lookAtRH;", "using namespace gizmo;" })
  {
    EXPECT_TRUE(dependentGlmLines(call).empty()) << call;
  }

  EXPECT_EQ(dependentGlmLines("a;\nb;\nglm::ortho\n(c);"), std::vector<std::size_t>{ 3 });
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
