#ifndef PROJECTCHECKERFIXTURES_H
#define PROJECTCHECKERFIXTURES_H

#include "ComponentRegistration.h"
#include "ComponentRegistry.h"
#include "ProjectChecker.h"

#include <nlohmann/json.hpp>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <memory>
#include <string>

namespace projectCheckerFixtures {
  using json = nlohmann::json;
  inline const std::filesystem::path sourceDir = std::filesystem::path(ECS3D_SOURCE_DIR) / "source";

  inline std::shared_ptr<ComponentRegistry> registry()
  {
    auto result = std::make_shared<ComponentRegistry>();
    registerDataComponents(*result);
    return result;
  }

  inline ProjectProblems check(const json& document)
  {
    return ProjectChecker(registry()).check(document);
  }

  inline std::string readText(const std::filesystem::path& file)
  {
    std::ifstream stream(file);
    return { std::istreambuf_iterator<char>(stream), std::istreambuf_iterator<char>() };
  }

  inline std::string describe(const ProjectProblems& problems)
  {
    std::string result;
    for (const auto& problem : problems)
    {
      result += problem.path + ": " + problem.message + "\n";
    }

    return result;
  }
}

#endif //PROJECTCHECKERFIXTURES_H
