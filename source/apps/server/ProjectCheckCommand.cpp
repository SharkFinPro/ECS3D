#include "ProjectCheckCommand.h"
#include <ComponentRegistration.h>
#include <ComponentRegistry.h>
#include <ProjectChecker.h>
#include <ProjectPaths.h>
#include <nlohmann/json.hpp>
#include <algorithm>
#include <exception>
#include <fstream>
#include <memory>
#include <ostream>

namespace {
  int checkFile(const std::string& argument, std::ostream& out)
  {
    if (argument.empty())
    {
      out << "--check-project needs a project folder or project.ecs3d.\n";
      return projectCheckUnreadable;
    }

    const auto file = locateProject(argument).projectFile;
    std::ifstream stream(file);
    if (!stream.is_open())
    {
      out << "Could not open " << pathToUtf8(file) << "\n";
      return projectCheckUnreadable;
    }

    nlohmann::json document;
    try
    {
      document = nlohmann::json::parse(stream);
    }
    catch (const nlohmann::json::exception& e)
    {
      out << pathToUtf8(file) << " is not JSON: " << e.what() << "\n";
      return projectCheckUnreadable;
    }

    const auto componentRegistry = std::make_shared<ComponentRegistry>();
    registerDataComponents(*componentRegistry);
    const auto problems = ProjectChecker(componentRegistry).check(document);

    for (const auto& [path, message, warning] : problems)
    {
      out << path << ": " << (warning ? "warning: " : "") << message << "\n";
    }

    const bool clean = std::ranges::all_of(problems, [](const ProjectProblem& problem) { return problem.warning; });
    if (problems.empty())
    {
      out << pathToUtf8(file) << ": no problems found in the scenes; asset records and prefabs are not checked\n";
    }

    return clean ? projectCheckClean : projectCheckFoundProblems;
  }
}

int runProjectCheck(const std::string& argument, std::ostream& out)
{
  try
  {
    return checkFile(argument, out);
  }
  catch (const std::exception& e)
  {
    out << "Could not check the project: " << e.what() << "\n";
    return projectCheckUnreadable;
  }
}
