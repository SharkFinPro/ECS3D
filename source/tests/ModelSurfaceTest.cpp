#include <gtest/gtest.h>

#include "TestScene.h"

#include "ModelSurface.h"
#include "StateDeltaStream.h"
#include "WireTypes.h"
#include "objects/Object.h"
#include "objects/components/ModelRenderer.h"
#include "objects/components/Transform.h"

#include <Protocol.h>
#include <glm/vec2.hpp>
#include <glm/vec3.hpp>
#include <nlohmann/json.hpp>
#include <array>
#include <cstddef>
#include <limits>
#include <memory>

namespace {
  void fillSurface(ModelRenderer& renderer)
  {
    renderer.setTwoSided(true);
    renderer.setTextureOffset({ 0.25f, 0.5f });
    renderer.setTextureScale({ 2.0f, 3.0f });
    renderer.setTextureScrollSpeed({ -1.0f, 0.5f });
  }

  void expectFilled(const ModelRenderer& renderer)
  {
    EXPECT_TRUE(renderer.getTwoSided());
    EXPECT_EQ(renderer.getTextureOffset(), glm::vec2(0.25f, 0.5f));
    EXPECT_EQ(renderer.getTextureScale(), glm::vec2(2.0f, 3.0f));
    EXPECT_EQ(renderer.getTextureScrollSpeed(), glm::vec2(-1.0f, 0.5f));
  }

  void expectDefaults(const ModelRenderer& renderer)
  {
    EXPECT_FALSE(renderer.getTwoSided());
    EXPECT_EQ(renderer.getTextureOffset(), glm::vec2(0.0f, 0.0f));
    EXPECT_EQ(renderer.getTextureScale(), glm::vec2(1.0f, 1.0f));
    EXPECT_EQ(renderer.getTextureScrollSpeed(), glm::vec2(0.0f, 0.0f));
  }

  void unpackInto(ModelRenderer& renderer, const net::Message& message)
  {
    net::MessageReader reader(message);
    static_cast<void>(reader.read<ComponentType>());
    renderer.unpack(reader);
  }

  // A packed renderer whose six texture floats are the given ones.
  net::Message packedSurface(const std::array<float, 6>& values)
  {
    net::Message message(net::MessageType::undefined);
    message.write(ComponentType::modelRenderer);
    message.write(false);
    message.write(0.0f);
    message.write(0.0f);
    message.write(1.0f);
    message.write(true);
    for (const float value : values)
    {
      message.write(value);
    }
    message.write(uuids::uuid());
    message.write(uuids::uuid());
    message.write(uuids::uuid());

    return message;
  }

  struct FakeRenderObject {
    bool twoSided = false;
    glm::vec2 offset{ 0.0f };
    glm::vec2 scale{ 0.0f };
    glm::vec2 scroll{ 0.0f };

    void setTwoSided(const bool value) { twoSided = value; }
    void setTextureOffset(const glm::vec2 value) { offset = value; }
    void setTextureScale(const glm::vec2 value) { scale = value; }
    void setTextureScroll(const glm::vec2 value) { scroll = value; }
  };
}

TEST(ModelSurface, SurvivesTheSaveAndWireRoundTrips)
{
  ModelRenderer source;
  expectDefaults(source);
  fillSurface(source);

  ModelRenderer loaded;
  loaded.loadFromJSON(source.serialize());
  expectFilled(loaded);

  net::Message message(net::MessageType::undefined);
  source.pack(message);
  ModelRenderer unpacked;
  unpackInto(unpacked, message);
  expectFilled(unpacked);
}

TEST(ModelSurface, AProjectWithoutTheFieldsLoadsWithTheDefaults)
{
  ModelRenderer source;
  auto data = source.serialize();
  for (const auto* key : { "twoSided", "textureOffset", "textureScale", "textureScrollSpeed" })
  {
    ASSERT_EQ(data.erase(key), 1u) << key;
  }

  ModelRenderer target;
  fillSurface(target);
  target.loadFromJSON(data);

  expectDefaults(target);
}

TEST(ModelSurface, SettersAndLoadKeepTheHeldValueForNonFiniteInput)
{
  ModelRenderer renderer;
  fillSurface(renderer);

  constexpr float nan = std::numeric_limits<float>::quiet_NaN();
  constexpr float infinity = std::numeric_limits<float>::infinity();
  renderer.setTextureOffset({ nan, 0.0f });
  renderer.setTextureScale({ 1.0f, infinity });
  renderer.setTextureScrollSpeed({ infinity, nan });
  expectFilled(renderer);

  auto data = renderer.serialize();
  data["textureOffset"] = { nullptr, 1.0 };
  data["textureScale"] = nullptr;
  data["textureScrollSpeed"] = { 1.0, std::numeric_limits<double>::infinity() };
  renderer.loadFromJSON(data);
  expectFilled(renderer);
}

TEST(ModelSurface, UnpackRefusesEachNonFiniteFloatAndChangesNothing)
{
  const std::array<float, 6> good{ 4.0f, 5.0f, 6.0f, 7.0f, 8.0f, 9.0f };

  for (std::size_t index = 0; index < good.size(); ++index)
  {
    auto values = good;
    values[index] = std::numeric_limits<float>::quiet_NaN();

    ModelRenderer renderer;
    fillSurface(renderer);
    EXPECT_THROW(unpackInto(renderer, packedSurface(values)), RefusedPayload) << index;
    expectFilled(renderer);
  }

  // Positive control: the same message with finite floats is taken.
  ModelRenderer renderer;
  unpackInto(renderer, packedSurface(good));
  EXPECT_EQ(renderer.getTextureScrollSpeed(), glm::vec2(8.0f, 9.0f));
}

TEST(ModelSurface, ViewsHandEveryOptionToTheRenderObject)
{
  ModelRenderer renderer;
  fillSurface(renderer);

  FakeRenderObject renderObject;
  pushModelSurface(renderObject, renderer);

  EXPECT_TRUE(renderObject.twoSided);
  EXPECT_EQ(renderObject.offset, glm::vec2(0.25f, 0.5f));
  EXPECT_EQ(renderObject.scale, glm::vec2(2.0f, 3.0f));
  EXPECT_EQ(renderObject.scroll, glm::vec2(-1.0f, 0.5f));
}

TEST(ModelSurface, AScrollingObjectSendsNoDelta)
{
  const auto scene = fixtures::makeScene();
  const auto object = fixtures::addObject(scene, "scrolling");
  const auto renderer = std::make_shared<ModelRenderer>();
  renderer->setTextureScrollSpeed({ 1.0f, 0.0f });
  object->addComponent(renderer);

  StateDeltaStream stream;
  ASSERT_TRUE(stream.next(*scene.objectManager, SceneStatus::running).has_value());

  EXPECT_FALSE(stream.next(*scene.objectManager, SceneStatus::running).has_value());

  // Positive control: the same stream does send when the object moves.
  object->getComponent<Transform>(ComponentType::transform)->setPosition({ 1.0f, 0.0f, 0.0f });
  EXPECT_TRUE(stream.next(*scene.objectManager, SceneStatus::running).has_value());
}
