#include <gtest/gtest.h>

#include "ComponentRegistration.h"
#include "ComponentRegistry.h"
#include "objects/components/Component.h"

#include <nlohmann/json.hpp>

#include <filesystem>
#include <fstream>
#include <istream>
#include <map>
#include <set>
#include <string>

namespace {
  using FieldNames = std::set<std::string>;

  // The field names in the guide's tables, by component heading.
  std::map<std::string, FieldNames> documentedFields(std::istream& reference)
  {
    std::map<std::string, FieldNames> documented;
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

    return documented;
  }

  FieldNames serializedFields(const nlohmann::json& sample)
  {
    FieldNames serialized;
    for (const auto& [key, _] : sample.items())
    {
      serialized.insert(key);
    }

    serialized.erase("type");
    serialized.erase("subType");
    return serialized;
  }
}

TEST(ProjectFieldReference, NamesExactlyTheSerializedFields)
{
  std::ifstream reference(std::filesystem::path(ECS3D_SOURCE_DIR) / "docs" / "guides" / "project-file-reference.md");
  ASSERT_TRUE(reference.is_open());
  auto documented = documentedFields(reference);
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
    auto fields = documented[name];
    if (sample.at("type") == "Collider")
    {
      fields.insert(shared.begin(), shared.end());
    }

    EXPECT_EQ(fields, serializedFields(sample)) << name;
  }
}
