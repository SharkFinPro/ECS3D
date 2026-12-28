#include <gtest/gtest.h>

#include "ComponentRegistration.h"
#include "ComponentRegistry.h"
#include "objects/components/Component.h"

#include <nlohmann/json.hpp>

#include <filesystem>
#include <fstream>
#include <map>
#include <set>
#include <string>

TEST(ProjectFieldReference, NamesExactlyTheSerializedFields)
{
  std::ifstream reference(std::filesystem::path(ECS3D_SOURCE_DIR) / "docs" / "guides" / "project-file-reference.md");
  ASSERT_TRUE(reference.is_open());
  std::map<std::string, std::set<std::string>> documented;
  std::string section;
  for (std::string line; std::getline(reference, line);)
  {
    if (line.starts_with("### "))
    {
      section = line.substr(4);
      documented[section];
    }
    else if (line.starts_with("## "))
    {
      section.clear();
    }
    else if (line.starts_with("| `") && !section.empty())
    {
      documented[section].insert(line.substr(3, line.find('`', 3) - 3));
    }
  }

  const auto shared = documented["Every collider"];
  ASSERT_FALSE(shared.empty());

  ComponentRegistry registry;
  registerDataComponents(registry);
  for (const auto& [heading, _] : documented)
  {
    EXPECT_TRUE(heading == "Every collider" || registry.isRegistered(heading)) << heading;
  }

  for (const auto& name : registry.registeredNames())
  {
    const nlohmann::json sample = registry.create(name)->serialize();
    std::set<std::string> serialized;
    for (const auto& [key, _] : sample.items())
    {
      if (key != "type" && key != "subType")
      {
        serialized.insert(key);
      }
    }

    auto fields = documented[name];
    if (sample.at("type") == "Collider")
    {
      fields.insert(shared.begin(), shared.end());
    }

    EXPECT_EQ(fields, serialized) << name;
  }
}
