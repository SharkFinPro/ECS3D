#include "ModelRenderer.h"
#include "ComponentFieldReader.h"
#include "FiniteCheck.h"
#include "WireTypes.h"
#include "../ObjectJournal.h"
#include <nlohmann/json.hpp>
#include <Protocol.h>
#include <algorithm>
#include <string>

namespace {
  glm::vec2 readWireVector(net::MessageReader& messageReader)
  {
    const auto x = messageReader.read<float>();
    const auto y = messageReader.read<float>();

    return { x, y };
  }

  // serialize() writes "" for an empty slot. Text that is not a uuid keeps the current asset.
  uuids::uuid readAssetSlot(const nlohmann::json& data, const char* key, const uuids::uuid& held)
  {
    const std::string text = data.at(key);
    return text.empty() ? uuids::uuid{} : uuids::uuid::from_string(text).value_or(held);
  }
}

ModelRenderer::ModelRenderer()
  : Component(ComponentType::modelRenderer)
{}

// Every write of a held value goes through here, or views go on drawing the old one.
template <typename T>
void ModelRenderer::assign(T& held, const T& value)
{
  if (held == value)
  {
    return;
  }

  held = value;
  objectJournal::note(m_owner, objectJournal::Topic::look);
}

bool ModelRenderer::getShouldRender() const
{
  return m_shouldRender;
}

void ModelRenderer::setShouldRender(const bool shouldRender)
{
  assign(m_shouldRender, shouldRender);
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

  assign(m_reflectivity, reflectivity);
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

  assign(m_refractivity, std::clamp(refractivity, 0.0f, 1.0f));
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

  assign(m_indexOfRefraction, std::clamp(indexOfRefraction, minimumIndexOfRefraction, maximumIndexOfRefraction));
}

bool ModelRenderer::getTwoSided() const
{
  return m_twoSided;
}

void ModelRenderer::setTwoSided(const bool twoSided)
{
  assign(m_twoSided, twoSided);
}

glm::vec2 ModelRenderer::getTextureOffset() const
{
  return m_textureOffset;
}

void ModelRenderer::setTextureOffset(const glm::vec2& offset)
{
  if (!finiteCheck::isFinite(offset))
  {
    return;
  }

  assign(m_textureOffset, offset);
}

glm::vec2 ModelRenderer::getTextureScale() const
{
  return m_textureScale;
}

void ModelRenderer::setTextureScale(const glm::vec2& scale)
{
  if (!finiteCheck::isFinite(scale))
  {
    return;
  }

  assign(m_textureScale, scale);
}

glm::vec2 ModelRenderer::getTextureScrollSpeed() const
{
  return m_textureScrollSpeed;
}

void ModelRenderer::setTextureScrollSpeed(const glm::vec2& speed)
{
  if (!finiteCheck::isFinite(speed))
  {
    return;
  }

  assign(m_textureScrollSpeed, speed);
}

float ModelRenderer::getAlphaCutoff() const
{
  return m_alphaCutoff;
}

void ModelRenderer::setAlphaCutoff(const float alphaCutoff)
{
  if (!finiteCheck::isFinite(alphaCutoff))
  {
    return;
  }

  assign(m_alphaCutoff, std::clamp(alphaCutoff, 0.0f, 1.0f));
}

const PlayerVisibility& ModelRenderer::getVisibility() const
{
  return m_visibility;
}

void ModelRenderer::setVisibility(const PlayerVisibility& visibility)
{
  assign(m_visibility, visibility);
}

uuids::uuid ModelRenderer::getModelUUID() const
{
  return m_modelUUID;
}

void ModelRenderer::setModelUUID(const uuids::uuid& modelUUID)
{
  assign(m_modelUUID, modelUUID);
}

uuids::uuid ModelRenderer::getTextureUUID() const
{
  return m_textureUUID;
}

void ModelRenderer::setTextureUUID(const uuids::uuid& textureUUID)
{
  assign(m_textureUUID, textureUUID);
}

uuids::uuid ModelRenderer::getSpecularMapUUID() const
{
  return m_specularMapUUID;
}

void ModelRenderer::setSpecularMapUUID(const uuids::uuid& specularMapUUID)
{
  assign(m_specularMapUUID, specularMapUUID);
}

bool ModelRenderer::canRender() const
{
  return !m_modelUUID.is_nil() && !m_textureUUID.is_nil() && !m_specularMapUUID.is_nil();
}

nlohmann::json ModelRenderer::serialize()
{
  nlohmann::json data = {
    { "type", "ModelRenderer" },
    { "shouldRender", m_shouldRender },
    { "reflectivity", m_reflectivity },
    { "refractivity", m_refractivity },
    { "indexOfRefraction", m_indexOfRefraction },
    { "twoSided", m_twoSided },
    { "alphaCutoff", m_alphaCutoff },
    { "textureOffset", { m_textureOffset.x, m_textureOffset.y } },
    { "textureScale", { m_textureScale.x, m_textureScale.y } },
    { "textureScrollSpeed", { m_textureScrollSpeed.x, m_textureScrollSpeed.y } },
    { "modelUUID", m_modelUUID.is_nil() ? "" : uuids::to_string(m_modelUUID) },
    { "textureUUID", m_textureUUID.is_nil() ? "" : uuids::to_string(m_textureUUID) },
    { "specularMapUUID", m_specularMapUUID.is_nil() ? "" : uuids::to_string(m_specularMapUUID) }
  };
  m_visibility.toJson(data);

  return data;
}

void ModelRenderer::loadFromJSON(const nlohmann::json& componentData)
{
  // First, since it refuses a payload before anything is assigned.
  loadSurfaceFromJSON(componentData);

  setShouldRender(componentData.at("shouldRender").get<bool>());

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

  setModelUUID(readAssetSlot(componentData, "modelUUID", m_modelUUID));
  setTextureUUID(readAssetSlot(componentData, "textureUUID", m_textureUUID));
  setSpecularMapUUID(readAssetSlot(componentData, "specularMapUUID", m_specularMapUUID));
}

void ModelRenderer::loadSurfaceFromJSON(const nlohmann::json& componentData)
{
  const auto twoSided = componentField::readBool("ModelRenderer", componentData, "twoSided");
  const auto visibility = PlayerVisibility::fromJson("ModelRenderer", componentData, {});

  const auto offset = readSurfaceVector(componentData, "textureOffset", m_textureOffset, glm::vec2(0.0f));
  const auto scale = readSurfaceVector(componentData, "textureScale", m_textureScale, glm::vec2(1.0f));
  const auto speed = readSurfaceVector(componentData, "textureScrollSpeed", m_textureScrollSpeed, glm::vec2(0.0f));

  setTwoSided(twoSided.value_or(false));
  setVisibility(visibility);
  setAlphaCutoff(componentField::readOptionalFloat(*this, componentData, "alphaCutoff", m_alphaCutoff).value_or(0.0f));
  setTextureOffset(offset);
  setTextureScale(scale);
  setTextureScrollSpeed(speed);
}

glm::vec2 ModelRenderer::readSurfaceVector(const nlohmann::json& componentData, const char* key,
                                           const glm::vec2& current, const glm::vec2& absent) const
{
  const auto it = componentData.find(key);
  if (it == componentData.end())
  {
    return absent;
  }

  return componentField::readVec2(*this, *it, key, current, componentField::NonNumber::skipped);
}

void ModelRenderer::pack(net::Message& message) const
{
  message.write(ComponentType::modelRenderer);

  message.write(m_shouldRender);
  message.write(m_reflectivity);
  message.write(m_refractivity);
  message.write(m_indexOfRefraction);

  message.write(m_twoSided);
  message.write(m_alphaCutoff);
  for (const auto& value : { m_textureOffset, m_textureScale, m_textureScrollSpeed })
  {
    message.write(value.x);
    message.write(value.y);
  }
  m_visibility.pack(message);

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
  const auto twoSided = messageReader.read<bool>();
  const auto alphaCutoff = messageReader.read<float>();
  const auto textureOffset = readWireVector(messageReader);
  const auto textureScale = readWireVector(messageReader);
  const auto textureScrollSpeed = readWireVector(messageReader);
  const auto visibility = PlayerVisibility::unpack(messageReader);
  const auto modelUUID = messageReader.read<uuids::uuid>();
  const auto textureUUID = messageReader.read<uuids::uuid>();
  const auto specularMapUUID = messageReader.read<uuids::uuid>();

  componentField::requireFinite(reflectivity, "ModelRenderer: non-finite reflectivity");
  componentField::requireFinite(refractivity, "ModelRenderer: non-finite refractivity");
  componentField::requireFinite(indexOfRefraction, "ModelRenderer: non-finite index of refraction");
  componentField::requireFinite(alphaCutoff, "ModelRenderer: non-finite alpha cutoff");
  componentField::requireFinite(textureOffset, "ModelRenderer: non-finite texture offset");
  componentField::requireFinite(textureScale, "ModelRenderer: non-finite texture scale");
  componentField::requireFinite(textureScrollSpeed, "ModelRenderer: non-finite texture scroll speed");

  setShouldRender(shouldRender);
  setReflectivity(reflectivity);
  setRefractivity(refractivity);
  setIndexOfRefraction(indexOfRefraction);
  setTwoSided(twoSided);
  setAlphaCutoff(alphaCutoff);
  setTextureOffset(textureOffset);
  setTextureScale(textureScale);
  setTextureScrollSpeed(textureScrollSpeed);
  setVisibility(visibility);
  setModelUUID(modelUUID);
  setTextureUUID(textureUUID);
  setSpecularMapUUID(specularMapUUID);
}
