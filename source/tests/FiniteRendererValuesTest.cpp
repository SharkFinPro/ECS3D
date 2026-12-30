#include <gtest/gtest.h>

#include "ComponentRegistration.h"
#include "ComponentRegistry.h"
#include "objects/components/LightRenderer.h"
#include "objects/components/ModelRenderer.h"
#include "objects/components/Transform.h"
#include "WireTypes.h"

#include <Protocol.h>
#include <glm/vec3.hpp>
#include <cstdint>
#include <limits>
#include <memory>
#include <nlohmann/json.hpp>

namespace {
  constexpr float notANumber = std::numeric_limits<float>::quiet_NaN();
  constexpr float infinity = std::numeric_limits<float>::infinity();

  template <typename T>
  std::shared_ptr<T> makeComponent(const char* name)
  {
    ComponentRegistry componentRegistry;
    registerDataComponents(componentRegistry);

    return std::dynamic_pointer_cast<T>(componentRegistry.create(name));
  }

  net::MessageReader readerPastTag(const net::Message& message)
  {
    net::MessageReader reader(message);
    static_cast<void>(reader.read<ComponentType>());
    return reader;
  }

  net::Message packedLight(const glm::vec3& color, const float ambient, const glm::vec3& direction)
  {
    net::Message message(net::MessageType::undefined);
    message.write(ComponentType::lightRenderer);
    message.write(static_cast<uint8_t>(LightType::spot));
    message.write(color);
    message.write(ambient);
    message.write(0.5f);
    message.write(0.25f);
    message.write(direction);
    message.write(30.0f);
    message.write(10.0f);
    message.write(100.0f);
    message.write(true);
    message.write(1.0f);
    return message;
  }

  net::Message packedModel(const float reflectivity, const float refractivity = 0.0f,
                           const float indexOfRefraction = 1.0f)
  {
    net::Message message(net::MessageType::undefined);
    message.write(ComponentType::modelRenderer);
    message.write(false);
    message.write(reflectivity);
    message.write(refractivity);
    message.write(indexOfRefraction);
    message.write(false);
    message.write(0.0f);
    for (const float value : { 0.0f, 0.0f, 1.0f, 1.0f, 0.0f, 0.0f })
    {
      message.write(value);
    }
    message.write(false);
    message.write(PlayerVisibility::everyPlayer);
    message.write(uuids::uuid());
    message.write(uuids::uuid());
    message.write(uuids::uuid());
    return message;
  }

  net::Message packedTransform(const glm::vec3& position, const glm::vec3& rotation, const glm::vec3& scale)
  {
    net::Message message(net::MessageType::undefined);
    message.write(ComponentType::transform);
    message.write(position);
    message.write(rotation);
    message.write(scale);
    return message;
  }

  nlohmann::json lightJson(const nlohmann::json& color, const nlohmann::json& ambient)
  {
    return {
      { "color", color },
      { "direction", { 0.0f, 0.0f, 1.0f } },
      { "ambient", ambient },
      { "diffuse", 0.5f },
      { "specular", 0.25f },
      { "coneAngle", 30.0f },
      { "lightType", "spot" }
    };
  }

  nlohmann::json transformJson(const nlohmann::json& position)
  {
    return {
      { "position", position },
      { "rotation", { 4.0f, 5.0f, 6.0f } },
      { "scale", { 7.0f, 8.0f, 9.0f } }
    };
  }
}

TEST(FiniteRendererValues, LightUnpackRefusesNonFiniteInputAndChangesNothing)
{
  for (const float bad : { notANumber, infinity })
  {
    const auto light = makeComponent<LightRenderer>("LightRenderer");
    ASSERT_NE(light, nullptr);
    light->setColor({ 0.1f, 0.2f, 0.3f });
    light->setAmbient(0.7f);
    light->setDirection({ 1.0f, 0.0f, 0.0f });

    const auto message = packedLight({ bad, 0.0f, 0.0f }, bad, { 0.0f, bad, 0.0f });
    auto reader = readerPastTag(message);
    const auto before = light->serialize();
    EXPECT_THROW(light->unpack(reader), RefusedPayload);

    EXPECT_EQ(light->serialize(), before);
  }
}

TEST(FiniteRendererValues, LightUnpackAppliesFiniteInput)
{
  const auto light = makeComponent<LightRenderer>("LightRenderer");
  ASSERT_NE(light, nullptr);

  const auto message = packedLight({ 0.4f, 0.5f, 0.6f }, 0.9f, { 0.0f, 1.0f, 0.0f });
  auto reader = readerPastTag(message);
  light->unpack(reader);

  EXPECT_EQ(light->getColor(), glm::vec3(0.4f, 0.5f, 0.6f));
  EXPECT_FLOAT_EQ(light->getAmbient(), 0.9f);
  EXPECT_EQ(light->getDirection(), glm::vec3(0.0f, 1.0f, 0.0f));
  EXPECT_FLOAT_EQ(light->getDiffuse(), 0.5f);
}

TEST(FiniteRendererValues, LightLoadFromJSONKeepsPriorValuesForNonFiniteInput)
{
  const auto light = makeComponent<LightRenderer>("LightRenderer");
  ASSERT_NE(light, nullptr);
  light->setColor({ 0.1f, 0.2f, 0.3f });
  light->setAmbient(0.7f);

  light->loadFromJSON(lightJson({ nullptr, 0.0f, 0.0f }, nullptr));
  EXPECT_EQ(light->getColor(), glm::vec3(0.1f, 0.2f, 0.3f));
  EXPECT_FLOAT_EQ(light->getAmbient(), 0.7f);

  light->loadFromJSON(lightJson({ std::numeric_limits<double>::infinity(), 0.0f, 0.0f },
                                std::numeric_limits<double>::quiet_NaN()));
  EXPECT_EQ(light->getColor(), glm::vec3(0.1f, 0.2f, 0.3f));
  EXPECT_FLOAT_EQ(light->getAmbient(), 0.7f);

  EXPECT_FLOAT_EQ(light->getDiffuse(), 0.5f);
  EXPECT_FLOAT_EQ(light->getSpecular(), 0.25f);
  EXPECT_FLOAT_EQ(light->getConeAngle(), 30.0f);
  EXPECT_EQ(light->getLightType(), LightType::spot);
}

TEST(FiniteRendererValues, LightLoadFromJSONAppliesFiniteInput)
{
  const auto light = makeComponent<LightRenderer>("LightRenderer");
  ASSERT_NE(light, nullptr);

  light->loadFromJSON(lightJson({ 0.4f, 0.5f, 0.6f }, 0.9f));

  EXPECT_EQ(light->getColor(), glm::vec3(0.4f, 0.5f, 0.6f));
  EXPECT_FLOAT_EQ(light->getAmbient(), 0.9f);
  EXPECT_FLOAT_EQ(light->getDiffuse(), 0.5f);
}

TEST(FiniteRendererValues, ModelUnpackRefusesNonFiniteReflectivityAndChangesNothing)
{
  for (const float bad : { notANumber, infinity })
  {
    const auto model = makeComponent<ModelRenderer>("ModelRenderer");
    ASSERT_NE(model, nullptr);
    model->setReflectivity(0.3f);
    model->setShouldRender(true);

    const auto message = packedModel(bad);
    auto reader = readerPastTag(message);
    EXPECT_THROW(model->unpack(reader), RefusedPayload);

    EXPECT_FLOAT_EQ(model->getReflectivity(), 0.3f);
    EXPECT_TRUE(model->getShouldRender());
  }
}

TEST(FiniteRendererValues, ModelUnpackAppliesFiniteReflectivity)
{
  const auto model = makeComponent<ModelRenderer>("ModelRenderer");
  ASSERT_NE(model, nullptr);
  model->setReflectivity(0.3f);

  const auto message = packedModel(0.8f);
  auto reader = readerPastTag(message);
  model->unpack(reader);

  EXPECT_FLOAT_EQ(model->getReflectivity(), 0.8f);
}

TEST(FiniteRendererValues, ModelLoadFromJSONKeepsPriorReflectivityForNonFiniteInput)
{
  const auto model = makeComponent<ModelRenderer>("ModelRenderer");
  ASSERT_NE(model, nullptr);
  model->setReflectivity(0.3f);

  nlohmann::json data = {
    { "shouldRender", true },
    { "reflectivity", nullptr },
    { "modelUUID", "" },
    { "textureUUID", "" },
    { "specularMapUUID", "" }
  };
  model->loadFromJSON(data);
  EXPECT_FLOAT_EQ(model->getReflectivity(), 0.3f);

  data["reflectivity"] = std::numeric_limits<double>::infinity();
  model->loadFromJSON(data);
  EXPECT_FLOAT_EQ(model->getReflectivity(), 0.3f);
  EXPECT_TRUE(model->getShouldRender());
}

TEST(FiniteRendererValues, ModelLoadFromJSONAppliesFiniteReflectivityAndDefaultsWhenAbsent)
{
  const auto model = makeComponent<ModelRenderer>("ModelRenderer");
  ASSERT_NE(model, nullptr);

  nlohmann::json data = {
    { "shouldRender", true },
    { "reflectivity", 0.6f },
    { "modelUUID", "" },
    { "textureUUID", "" },
    { "specularMapUUID", "" }
  };
  model->loadFromJSON(data);
  EXPECT_FLOAT_EQ(model->getReflectivity(), 0.6f);

  data.erase("reflectivity");
  model->loadFromJSON(data);
  EXPECT_FLOAT_EQ(model->getReflectivity(), 0.0f);
}

TEST(FiniteRendererValues, ModelUnpackRefusesNonFiniteRefractionAndChangesNothing)
{
  for (const float bad : { notANumber, infinity })
  {
    for (const auto& message : { packedModel(0.1f, bad, 1.5f), packedModel(0.1f, 0.5f, bad) })
    {
      const auto model = makeComponent<ModelRenderer>("ModelRenderer");
      ASSERT_NE(model, nullptr);
      const auto before = model->serialize();

      auto reader = readerPastTag(message);
      EXPECT_THROW(model->unpack(reader), RefusedPayload);

      EXPECT_EQ(model->serialize(), before);
    }
  }
}

TEST(FiniteRendererValues, ModelRefractionSettersAndUnpackClamp)
{
  const auto model = makeComponent<ModelRenderer>("ModelRenderer");
  ASSERT_NE(model, nullptr);

  model->setRefractivity(2.0f);
  model->setIndexOfRefraction(50.0f);
  EXPECT_FLOAT_EQ(model->getRefractivity(), 1.0f);
  EXPECT_FLOAT_EQ(model->getIndexOfRefraction(), ModelRenderer::maximumIndexOfRefraction);

  model->setRefractivity(-1.0f);
  model->setIndexOfRefraction(0.0f);
  EXPECT_FLOAT_EQ(model->getRefractivity(), 0.0f);
  EXPECT_FLOAT_EQ(model->getIndexOfRefraction(), ModelRenderer::minimumIndexOfRefraction);

  const auto message = packedModel(0.0f, 7.0f, -3.0f);
  auto reader = readerPastTag(message);
  model->unpack(reader);
  EXPECT_FLOAT_EQ(model->getRefractivity(), 1.0f);
  EXPECT_FLOAT_EQ(model->getIndexOfRefraction(), ModelRenderer::minimumIndexOfRefraction);
}

TEST(FiniteRendererValues, ModelLoadFromJSONReadsRefractionAndDefaultsWhenAbsent)
{
  const auto model = makeComponent<ModelRenderer>("ModelRenderer");
  ASSERT_NE(model, nullptr);

  nlohmann::json data = {
    { "shouldRender", true },
    { "refractivity", 0.8f },
    { "indexOfRefraction", 1.5f },
    { "modelUUID", "" },
    { "textureUUID", "" },
    { "specularMapUUID", "" }
  };
  model->loadFromJSON(data);
  EXPECT_FLOAT_EQ(model->getRefractivity(), 0.8f);
  EXPECT_FLOAT_EQ(model->getIndexOfRefraction(), 1.5f);

  data["refractivity"] = nullptr;
  data["indexOfRefraction"] = std::numeric_limits<double>::infinity();
  model->loadFromJSON(data);
  EXPECT_FLOAT_EQ(model->getRefractivity(), 0.8f);
  EXPECT_FLOAT_EQ(model->getIndexOfRefraction(), 1.5f);

  data.erase("refractivity");
  data.erase("indexOfRefraction");
  model->loadFromJSON(data);
  EXPECT_FLOAT_EQ(model->getRefractivity(), 0.0f);
  EXPECT_FLOAT_EQ(model->getIndexOfRefraction(), 1.0f);
}

TEST(FiniteRendererValues, TransformUnpackRefusesNonFiniteInputAndChangesNothing)
{
  for (const float bad : { notANumber, infinity })
  {
    const auto transform = makeComponent<Transform>("Transform");
    ASSERT_NE(transform, nullptr);
    transform->setPosition({ 1.0f, 2.0f, 3.0f });
    transform->setRotation({ 0.0f, 0.0f, 0.0f });
    transform->setScale({ 1.0f, 1.0f, 1.0f });

    const auto message = packedTransform({ bad, 0.0f, 0.0f }, { 4.0f, 5.0f, 6.0f }, { 1.0f, bad, 1.0f });
    auto reader = readerPastTag(message);
    EXPECT_THROW(transform->unpack(reader), RefusedPayload);

    EXPECT_EQ(transform->getLocalPosition(), glm::vec3(1.0f, 2.0f, 3.0f));
    EXPECT_EQ(transform->getLocalRotation(), glm::vec3(0.0f, 0.0f, 0.0f));
    EXPECT_EQ(transform->getLocalScale(), glm::vec3(1.0f, 1.0f, 1.0f));
  }
}

TEST(FiniteRendererValues, TransformUnpackAppliesFiniteInput)
{
  const auto transform = makeComponent<Transform>("Transform");
  ASSERT_NE(transform, nullptr);

  const auto message = packedTransform({ 1.0f, 2.0f, 3.0f }, { 4.0f, 5.0f, 6.0f }, { 7.0f, 8.0f, 9.0f });
  auto reader = readerPastTag(message);
  transform->unpack(reader);

  EXPECT_EQ(transform->getLocalPosition(), glm::vec3(1.0f, 2.0f, 3.0f));
  EXPECT_EQ(transform->getLocalRotation(), glm::vec3(4.0f, 5.0f, 6.0f));
  EXPECT_EQ(transform->getLocalScale(), glm::vec3(7.0f, 8.0f, 9.0f));
}

TEST(FiniteRendererValues, TransformLoadFromJSONKeepsPriorValuesForNonFiniteInput)
{
  const auto transform = makeComponent<Transform>("Transform");
  ASSERT_NE(transform, nullptr);
  transform->setPosition({ 1.0f, 2.0f, 3.0f });

  transform->loadFromJSON(transformJson({ nullptr, 0.0f, 0.0f }));
  EXPECT_EQ(transform->getLocalPosition(), glm::vec3(1.0f, 2.0f, 3.0f));

  transform->loadFromJSON(transformJson({ std::numeric_limits<double>::infinity(), 0.0f, 0.0f }));
  EXPECT_EQ(transform->getLocalPosition(), glm::vec3(1.0f, 2.0f, 3.0f));

  EXPECT_EQ(transform->getLocalRotation(), glm::vec3(4.0f, 5.0f, 6.0f));
  EXPECT_EQ(transform->getLocalScale(), glm::vec3(7.0f, 8.0f, 9.0f));
}

TEST(FiniteRendererValues, TransformLoadFromJSONAppliesFiniteInput)
{
  const auto transform = makeComponent<Transform>("Transform");
  ASSERT_NE(transform, nullptr);

  transform->loadFromJSON(transformJson({ 1.0f, 2.0f, 3.0f }));

  EXPECT_EQ(transform->getLocalPosition(), glm::vec3(1.0f, 2.0f, 3.0f));
  EXPECT_EQ(transform->getLocalRotation(), glm::vec3(4.0f, 5.0f, 6.0f));
}

namespace {
  uuids::uuid modelAssetId(const char* text)
  {
    return uuids::uuid::from_string(text).value();
  }

  const uuids::uuid modelId = modelAssetId("11111111-1111-1111-1111-111111111111");
  const uuids::uuid textureId = modelAssetId("22222222-2222-2222-2222-222222222222");
  const uuids::uuid specularId = modelAssetId("33333333-3333-3333-3333-333333333333");

  void fillModel(ModelRenderer& model)
  {
    model.setShouldRender(true);
    model.setReflectivity(0.4f);
    model.setRefractivity(0.6f);
    model.setIndexOfRefraction(1.5f);
    model.setModelUUID(modelId);
    model.setTextureUUID(textureId);
    model.setSpecularMapUUID(specularId);
  }

  void expectModelFilled(const ModelRenderer& model)
  {
    EXPECT_TRUE(model.getShouldRender());
    EXPECT_FLOAT_EQ(model.getReflectivity(), 0.4f);
    EXPECT_FLOAT_EQ(model.getRefractivity(), 0.6f);
    EXPECT_FLOAT_EQ(model.getIndexOfRefraction(), 1.5f);
    EXPECT_EQ(model.getModelUUID(), modelId);
    EXPECT_EQ(model.getTextureUUID(), textureId);
    EXPECT_EQ(model.getSpecularMapUUID(), specularId);
  }
}

TEST(ModelRendererAccessors, GettersReturnWhatTheirSettersStored)
{
  ModelRenderer model;

  // Positive control: the defaults differ from what is stored below.
  EXPECT_FALSE(model.getShouldRender());
  EXPECT_TRUE(model.getModelUUID().is_nil());
  EXPECT_TRUE(model.getTextureUUID().is_nil());
  EXPECT_TRUE(model.getSpecularMapUUID().is_nil());

  fillModel(model);

  expectModelFilled(model);
}

TEST(ModelRendererAccessors, SurvivesSerializeAndLoadFromJSON)
{
  ModelRenderer source;
  fillModel(source);

  ModelRenderer loaded;
  loaded.loadFromJSON(source.serialize());

  expectModelFilled(loaded);
}

TEST(ModelRendererAccessors, IgnoresAPipelineKeyInAProjectAndDoesNotWriteItBack)
{
  ModelRenderer source;
  fillModel(source);

  auto saved = source.serialize();
  saved["useStandardPipeline"] = false;

  ModelRenderer loaded;
  loaded.loadFromJSON(saved);

  expectModelFilled(loaded);
  EXPECT_FALSE(loaded.serialize().contains("useStandardPipeline"));
}

TEST(ModelRendererAccessors, SurvivesPackAndUnpack)
{
  ModelRenderer source;
  fillModel(source);

  net::Message message(net::MessageType::undefined);
  source.pack(message);

  ModelRenderer unpacked;
  auto reader = readerPastTag(message);
  unpacked.unpack(reader);

  expectModelFilled(unpacked);
}

TEST(ModelRendererAccessors, CanRenderNeedsModelTextureAndSpecularMap)
{
  ModelRenderer model;
  EXPECT_FALSE(model.canRender());

  fillModel(model);
  EXPECT_TRUE(model.canRender());
}

TEST(ModelRendererAccessors, CannotRenderWithoutAModel)
{
  ModelRenderer model;
  fillModel(model);
  model.setModelUUID(uuids::uuid());

  EXPECT_FALSE(model.canRender());
}

TEST(ModelRendererAccessors, CannotRenderWithoutATexture)
{
  ModelRenderer model;
  fillModel(model);
  model.setTextureUUID(uuids::uuid());

  EXPECT_FALSE(model.canRender());
}

TEST(ModelRendererAccessors, CannotRenderWithoutASpecularMap)
{
  ModelRenderer model;
  fillModel(model);
  model.setSpecularMapUUID(uuids::uuid());

  EXPECT_FALSE(model.canRender());
}
