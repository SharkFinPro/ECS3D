#include "ModelRenderer.h"
#include "ComponentFieldReader.h"
#include "FiniteCheck.h"
#include "WireTypes.h"
#include <nlohmann/json.hpp>
#include <Protocol.h>
#include <algorithm>

ModelRenderer::ModelRenderer()
  : Component(ComponentType::modelRenderer)
{}

bool ModelRenderer::getShouldRender() const
{
  return m_shouldRender;
}

void ModelRenderer::setShouldRender(const bool shouldRender)
{
  m_shouldRender = shouldRender;
}

float ModelRenderer::getReflectivity() const
{
  return m_reflectivity;
}

void ModelRenderer::setReflectivity(const float reflectivity)
{
  if (!finiteCheck::isFinite(reflectivity))
  {
    return;
  }

  m_reflectivity = reflectivity;
}

float ModelRenderer::getRefractivity() const
{
  return m_refractivity;
}

void ModelRenderer::setRefractivity(const float refractivity)
{
  if (!finiteCheck::isFinite(refractivity))
  {
    return;
  }

  m_refractivity = std::clamp(refractivity, 0.0f, 1.0f);
}

float ModelRenderer::getIndexOfRefraction() const
{
  return m_indexOfRefraction;
}

void ModelRenderer::setIndexOfRefraction(const float indexOfRefraction)
{
  if (!finiteCheck::isFinite(indexOfRefraction))
  {
    return;
  }

  m_indexOfRefraction = std::clamp(indexOfRefraction, minimumIndexOfRefraction, maximumIndexOfRefraction);
}

uuids::uuid ModelRenderer::getModelUUID() const
{
  return m_modelUUID;
}

void ModelRenderer::setModelUUID(const uuids::uuid& modelUUID)
{
  m_modelUUID = modelUUID;
}

uuids::uuid ModelRenderer::getTextureUUID() const
{
  return m_textureUUID;
}

void ModelRenderer::setTextureUUID(const uuids::uuid& textureUUID)
{
  m_textureUUID = textureUUID;
}

uuids::uuid ModelRenderer::getSpecularMapUUID() const
{
  return m_specularMapUUID;
}

void ModelRenderer::setSpecularMapUUID(const uuids::uuid& specularMapUUID)
{
  m_specularMapUUID = specularMapUUID;
}

bool ModelRenderer::canRender() const
{
  return !m_modelUUID.is_nil() && !m_textureUUID.is_nil() && !m_specularMapUUID.is_nil();
}

nlohmann::json ModelRenderer::serialize()
{
  const nlohmann::json data = {
    { "type", "ModelRenderer" },
    { "shouldRender", m_shouldRender },
    { "reflectivity", m_reflectivity },
    { "refractivity", m_refractivity },
    { "indexOfRefraction", m_indexOfRefraction },
    { "modelUUID", m_modelUUID.is_nil() ? "" : uuids::to_string(m_modelUUID) },
    { "textureUUID", m_textureUUID.is_nil() ? "" : uuids::to_string(m_textureUUID) },
    { "specularMapUUID", m_specularMapUUID.is_nil() ? "" : uuids::to_string(m_specularMapUUID) }
  };

  return data;
}

void ModelRenderer::loadFromJSON(const nlohmann::json& componentData)
{
  m_shouldRender = componentData.at("shouldRender");

  // A project may omit reflectivity.
  if (const auto it = componentData.find("reflectivity"); it != componentData.end())
  {
    setReflectivity(componentField::readFloat(*this, *it, "reflectivity", m_reflectivity,
                                              componentField::NonNumber::skipped));
  }
  else
  {
    setReflectivity(0.0f);
  }

  if (const auto it = componentData.find("refractivity"); it != componentData.end())
  {
    setRefractivity(componentField::readFloat(*this, *it, "refractivity", m_refractivity,
                                              componentField::NonNumber::skipped));
  }
  else
  {
    setRefractivity(0.0f);
  }

  if (const auto it = componentData.find("indexOfRefraction"); it != componentData.end())
  {
    setIndexOfRefraction(componentField::readFloat(*this, *it, "indexOfRefraction", m_indexOfRefraction,
                                                   componentField::NonNumber::skipped));
  }
  else
  {
    setIndexOfRefraction(minimumIndexOfRefraction);
  }

  if (const auto modelUUID = uuids::uuid::from_string(std::string(componentData.at("modelUUID"))); modelUUID.has_value())
  {
    m_modelUUID = modelUUID.value();
  }

  if (const auto textureUUID = uuids::uuid::from_string(std::string(componentData.at("textureUUID"))); textureUUID.has_value())
  {
    m_textureUUID = textureUUID.value();
  }

  if (const auto specularMapUUID = uuids::uuid::from_string(std::string(componentData.at("specularMapUUID"))); specularMapUUID.has_value())
  {
    m_specularMapUUID = specularMapUUID.value();
  }
}

void ModelRenderer::pack(net::Message& message) const
{
  message.write(ComponentType::modelRenderer);

  message.write(m_shouldRender);
  message.write(m_reflectivity);
  message.write(m_refractivity);
  message.write(m_indexOfRefraction);

  message.write(m_modelUUID);
  message.write(m_textureUUID);
  message.write(m_specularMapUUID);
}

void ModelRenderer::unpack(net::MessageReader& messageReader)
{
  const auto shouldRender = messageReader.read<bool>();
  const auto reflectivity = messageReader.read<float>();
  const auto refractivity = messageReader.read<float>();
  const auto indexOfRefraction = messageReader.read<float>();
  const auto modelUUID = messageReader.read<uuids::uuid>();
  const auto textureUUID = messageReader.read<uuids::uuid>();
  const auto specularMapUUID = messageReader.read<uuids::uuid>();

  componentField::requireFinite(reflectivity, "ModelRenderer: non-finite reflectivity");
  componentField::requireFinite(refractivity, "ModelRenderer: non-finite refractivity");
  componentField::requireFinite(indexOfRefraction, "ModelRenderer: non-finite index of refraction");

  m_shouldRender = shouldRender;
  setReflectivity(reflectivity);
  setRefractivity(refractivity);
  setIndexOfRefraction(indexOfRefraction);
  m_modelUUID = modelUUID;
  m_textureUUID = textureUUID;
  m_specularMapUUID = specularMapUUID;
}
