#include <gtest/gtest.h>

#include "TestScene.h"
#include <ComponentRegistry.h>
#include <objects/ComponentFieldDelta.h>
#include <objects/components/Component.h>
#include <nlohmann/json.hpp>

#include <algorithm>
#include <cstddef>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <regex>
#include <set>
#include <string>
#include <vector>

// The Inspector's handlers need ImGui and a GPU cache, so these read their sources: a widget that shows a field as
// mixed, or reports an edit, without naming the field would not reach the rest of a multi-selection.
namespace {
  struct HandlerSource {
    std::string name;
    std::string text;
  };

  std::vector<HandlerSource> handlerSources()
  {
    const auto directory =
      std::filesystem::path(ECS3D_SOURCE_DIR) / "source" / "libs" / "editor" / "components";

    std::vector<HandlerSource> sources;
    for (const auto& entry : std::filesystem::directory_iterator(directory))
    {
      if (entry.path().extension() == ".cpp")
      {
        std::ifstream file(entry.path(), std::ios::binary);
        sources.push_back({ entry.path().filename().string(),
                            { std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>() } });
      }
    }

    return sources;
  }

  std::set<std::string> matches(const std::string& text, const std::regex& pattern)
  {
    std::set<std::string> found;
    for (std::sregex_iterator it(text.begin(), text.end(), pattern), end; it != end; ++it)
    {
      found.insert((*it)[1].str());
    }

    return found;
  }

  std::set<std::string> namedKeys(const std::string& text)
  {
    return matches(text, std::regex(R"rx(mixed\.(?:edited|picked)\("(\w+)")rx"));
  }

  // Whether naming one of `named` also carries `key`, as a source model carries its hull or mesh.
  bool isCarried(const std::string& key, const std::set<std::string>& named)
  {
    const nlohmann::json geometry{ { "vertices", 0 }, { "indices", 0 }, { "mesh", 0 }, { "sourceModel", 0 } };

    return std::ranges::any_of(named, [&](const std::string& name) {
      const auto linked = componentFieldDelta::withLinkedKeys({ name }, geometry);
      return std::ranges::find(linked, key) != linked.end();
    });
  }
}

TEST(MixedFieldNaming, EveryFieldShownAsMixedIsNamedByItsWidget)
{
  std::size_t checked = 0;
  for (const auto& [file, text] : handlerSources())
  {
    const auto named = namedKeys(text);
    for (const auto& key : matches(text, std::regex(R"rx(mixed\.contains\("(\w+)"\))rx")))
    {
      EXPECT_TRUE(isCarried(key, named)) << file << " never names \"" << key << "\"";
      ++checked;
    }
  }

  EXPECT_GT(checked, 50u);
}

TEST(MixedFieldNaming, NoHandlerReportsAnEditWithoutNamingAField)
{
  const std::regex bare(R"rx(edited\s*\|?=\s*true|return true;)rx");
  ASSERT_TRUE(std::regex_search("      edited = true;", bare));

  for (const auto& [file, text] : handlerSources())
  {
    // These report to a handler, which names the field.
    if (file.starts_with("ConvexHull"))
    {
      continue;
    }

    EXPECT_FALSE(std::regex_search(text, bare)) << file;
  }
}

TEST(MixedFieldNaming, EveryNamedKeyIsOneSomeComponentSerializes)
{
  const auto scene = fixtures::makeScene();

  std::set<std::string> serialized;
  for (const auto* type : { "Transform", "RigidBody", "ModelRenderer", "LightRenderer", "Box", "Sphere", "Capsule",
                            "Cylinder", "ConvexMesh", "Terrain", "PlayerController", "Camera", "HingeJoint",
                            "ParticleEmitter", "AudioSource", "AudioListener", "ConstantMotion", "Environment",
                            "PostProcessing", "StaticMesh", "Animator" })
  {
    const auto component = scene.componentRegistry->create(type);
    ASSERT_NE(component, nullptr) << type;
    const nlohmann::json data = component->serialize();
    for (const auto& [key, value] : data.items())
    {
      serialized.insert(key);
    }
  }

  for (const auto& [file, text] : handlerSources())
  {
    for (const auto& key : namedKeys(text))
    {
      EXPECT_TRUE(serialized.contains(key)) << file << " names \"" << key << "\"";
    }
  }
}
