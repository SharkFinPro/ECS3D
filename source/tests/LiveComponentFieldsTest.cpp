#include <gtest/gtest.h>

#include "ComponentRegistration.h"
#include "ComponentRegistry.h"
#include "objects/LiveComponentFields.h"
#include "objects/components/AudioSource.h"
#include "objects/components/Script.h"

#include <nlohmann/json.hpp>
#include <algorithm>
#include <string>
#include <vector>

namespace {
  ComponentRegistry makeRegistry()
  {
    ComponentRegistry registry;
    registerDataComponents(registry);

    return registry;
  }
}

TEST(LiveComponentFields, ReadsTheLiveValues)
{
  const auto registry = makeRegistry();
  AudioSource source;
  source.start();
  source.setVolume(0.25f);
  Script script("Spinner");

  EXPECT_EQ(liveComponentFields::values(source, registry).at("volume"), 0.25);
  EXPECT_TRUE(liveComponentFields::values(script, registry).empty());
  EXPECT_TRUE(liveComponentFields::list(script, registry).empty());
}

TEST(LiveComponentFields, DoesNotListWhatDoesNotChangeAnAnimatorsPlaying)
{
  const auto registry = makeRegistry();
  const auto fields = liveComponentFields::list(*registry.create("Animator"), registry);

  ASSERT_EQ(fields.size(), 1u);
  EXPECT_EQ(fields.front().name, "playOnStart");
}

TEST(LiveComponentFields, DoesNotListAColliderMesh)
{
  const auto registry = makeRegistry();

  for (const std::string kind : { "StaticMesh", "ConvexMesh" })
  {
    SCOPED_TRACE(kind);
    const auto fields = liveComponentFields::list(*registry.create(kind), registry);
    const auto has = [&fields](const std::string& name)
    {
      return std::ranges::any_of(fields, [&name](const auto& field) { return field.name == name; });
    };

    EXPECT_TRUE(has("position"));
    for (const auto* name : { "mesh", "vertexCount", "triangleCount", "vertices", "indices" })
    {
      EXPECT_FALSE(has(name)) << name;
    }
  }
}

TEST(LiveComponentFields, ListsTheAnimatableFields)
{
  const auto registry = makeRegistry();
  const auto names = [&registry](const std::string& kind)
  {
    std::vector<std::string> result;
    for (const auto& field : liveComponentFields::list(*registry.create(kind), registry))
    {
      result.push_back(field.name);
    }

    return result;
  };

  using Names = std::vector<std::string>;
  EXPECT_EQ(names("LightRenderer"), (Names{ "ambient", "castsShadows", "color", "coneAngle", "diffuse", "direction",
    "lightType", "range", "shadowDistance", "shadowSoftness", "specular" }));
  EXPECT_EQ(names("Camera"), (Names{ "active", "direction", "farPlane", "fov", "nearPlane" }));
  EXPECT_EQ(names("Transform"), (Names{ "position", "rotation", "scale" }));
  EXPECT_EQ(names("Environment"), (Names{ "discColor", "discDirection", "discGlow", "discGlowFalloff", "discRadius",
    "fogAmbient", "fogAnisotropy", "fogBaseHeight", "fogColor", "fogDensity", "fogHeightFalloff", "fogMaxDistance",
    "groundColor", "horizonColor", "horizonFalloff", "starDensity", "starIntensity", "zenithColor" }));
}
