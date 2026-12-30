#include <gtest/gtest.h>

#include "ComponentRegistration.h"
#include "ComponentRegistry.h"
#include "WireTypes.h"
#include "objects/components/Component.h"
#include "objects/components/PostProcessing.h"

#include <Protocol.h>
#include <nlohmann/json.hpp>
#include <limits>
#include <memory>

namespace {
  // Differs from the default in every field, and is inside every limit.
  [[nodiscard]] PostEffects distinct()
  {
    return {
      .isVolume = true,
      .volumeSize = { 2.0f, 3.0f, 4.0f },
      .blendDistance = 5.0f,
      .priority = -7,
      .toneMap = postProcessing::ToneMap::acesFitted,
      .autoExposure = true,
      .exposureEv = 1.5f,
      .bloom = true,
      .bloomIntensity = 0.25f,
      .bloomThreshold = 2.5f
    };
  }
}

TEST(PostProcessing, TheRegistryCreatesOneByItsKeyAndTheTypeMapsAgree)
{
  ComponentRegistry registry;
  registerDataComponents(registry);

  const auto created = std::dynamic_pointer_cast<PostProcessing>(registry.create("PostProcessing"));

  ASSERT_NE(created, nullptr);
  EXPECT_EQ(created->getType(), ComponentType::postProcessing);
  EXPECT_EQ(created->getEffects(), PostEffects{});
  EXPECT_EQ(componentTypeToRegistryKey.at(ComponentType::postProcessing), "PostProcessing");
  EXPECT_EQ(componentTypeToString.at(ComponentType::postProcessing), "Post Processing");
}

TEST(PostProcessing, ItsJsonAndWireRoundTripEveryField)
{
  PostProcessing source;
  source.setEffects(distinct());

  PostProcessing fromJson;
  fromJson.loadFromJSON(source.serialize());
  EXPECT_EQ(fromJson.getEffects(), distinct());

  net::Message message(net::MessageType::sceneEdit);
  source.pack(message);
  net::MessageReader reader(message);
  EXPECT_EQ(reader.read<ComponentType>(), ComponentType::postProcessing);

  PostProcessing fromWire;
  fromWire.unpack(reader);
  EXPECT_EQ(fromWire.getEffects(), distinct());
}

TEST(PostProcessing, OutOfRangeValuesAreClampedAndNonFiniteOnesKeepTheHeldValue)
{
  PostProcessing component;
  component.setEffects(distinct());

  PostEffects effects = distinct();
  effects.volumeSize = { -1.0f, 2.0f, 3.0f };
  effects.blendDistance = -1.0f;
  effects.exposureEv = 100.0f;
  effects.bloomIntensity = -1.0f;
  effects.bloomThreshold = std::numeric_limits<float>::quiet_NaN();
  component.setEffects(effects);

  const PostEffects held = component.getEffects();
  EXPECT_EQ(held.volumeSize, glm::vec3(0.0f, 2.0f, 3.0f));
  EXPECT_EQ(held.blendDistance, 0.0f);
  EXPECT_EQ(held.exposureEv, postProcessing::maxExposureEv);
  EXPECT_EQ(held.bloomIntensity, postProcessing::minBloomIntensity);
  EXPECT_EQ(held.bloomThreshold, distinct().bloomThreshold);
}

TEST(PostProcessing, AnUnknownToneMapIsRefusedAndChangesNothing)
{
  PostProcessing component;

  EXPECT_THROW(component.loadFromJSON({ { "exposureEv", 2.0 }, { "toneMap", "filmic" } }), RefusedPayload);
  EXPECT_EQ(component.getEffects(), PostEffects{});

  component.loadFromJSON({ { "exposureEv", 2.0 }, { "toneMap", "reinhard" } });
  EXPECT_EQ(component.getEffects().toneMap, postProcessing::ToneMap::reinhard);
  EXPECT_EQ(component.getEffects().exposureEv, 2.0f);
}
