#include "ModelRendererBindings.h"
#include "BindingContext.h"
#include <assets/AssetRegistry.h>
#include <objects/Object.h>
#include <objects/ObjectManager.h>
#include <objects/components/Component.h>
#include <objects/components/ModelRenderer.h>
#include <glm/vec2.hpp>
#include <memory>
#include <optional>
#include <string>
#include <utility>

namespace {
  // Returned strings point into this buffer, valid until the next ModelRendererBindings call on the
  // same thread. Scripts run synchronously on the server loop thread, so the managed caller marshals the
  // result to a C# string immediately (see World.cs / ModelRenderer.cs) before the next call overwrites it.
  thread_local std::string s_returnBuffer;

  const char* store(std::string value)
  {
    s_returnBuffer = std::move(value);
    return s_returnBuffer.c_str();
  }

  // Also hands back the parsed object uuid, so a setter that needs to record a replicated edit doesn't
  // have to re-parse the string it just resolved.
  std::shared_ptr<ModelRenderer> find(const char* uuid, uuids::uuid* outObjectUUID = nullptr)
  {
    const auto objectManager = BindingContext::getObjectManager();
    if (!objectManager || !uuid)
    {
      return nullptr;
    }

    const auto parsed = uuids::uuid::from_string(std::string(uuid));
    if (!parsed.has_value())
    {
      return nullptr;
    }

    const auto object = objectManager->getObjectByUUID(parsed.value());
    if (!object)
    {
      return nullptr;
    }

    const auto modelRenderer = object->getComponent<ModelRenderer>(ComponentType::modelRenderer);
    if (modelRenderer && outObjectUUID)
    {
      *outObjectUUID = parsed.value();
    }

    return modelRenderer;
  }

  // Validate an asset uuid string against the AssetRegistry: it must parse, be registered, and be of the
  // expected type. An unknown or wrong-typed asset fails safely rather than being assigned.
  bool resolveAsset(const char* assetUUID, const AssetType expected, uuids::uuid& out)
  {
    const auto assetRegistry = BindingContext::getAssetRegistry();
    if (!assetRegistry || !assetUUID)
    {
      return false;
    }

    const auto parsed = uuids::uuid::from_string(std::string(assetUUID));
    if (!parsed.has_value())
    {
      return false;
    }

    if (!assetRegistry->getByUUIDOfType(parsed.value(), expected))
    {
      return false;
    }

    out = parsed.value();
    return true;
  }

  void readVector(const char* uuid, glm::vec2 (ModelRenderer::*getter)() const, float* x, float* y)
  {
    const auto modelRenderer = find(uuid);
    if (!modelRenderer || !x || !y)
    {
      return;
    }

    const auto value = (modelRenderer.get()->*getter)();
    *x = value.x;
    *y = value.y;
  }

  void writeVector(const char* uuid, glm::vec2 (ModelRenderer::*getter)() const,
                   void (ModelRenderer::*setter)(const glm::vec2&), const glm::vec2& value)
  {
    uuids::uuid objectUUID;
    const auto modelRenderer = find(uuid, &objectUUID);
    if (!modelRenderer)
    {
      return;
    }

    const auto before = (modelRenderer.get()->*getter)();
    (modelRenderer.get()->*setter)(value);

    if ((modelRenderer.get()->*getter)() != before)
    {
      BindingContext::recordComponentEdit(objectUUID, modelRenderer);
    }
  }

  void writeVisibility(const char* uuid, const std::optional<bool> hidden, const std::optional<uint64_t> players)
  {
    uuids::uuid objectUUID;
    const auto modelRenderer = find(uuid, &objectUUID);
    if (!modelRenderer)
    {
      return;
    }

    auto visibility = modelRenderer->getVisibility();
    visibility.hiddenFromOwnCamera = hidden.value_or(visibility.hiddenFromOwnCamera);
    visibility.visibleToPlayers = players.value_or(visibility.visibleToPlayers);

    if (visibility != modelRenderer->getVisibility())
    {
      modelRenderer->setVisibility(visibility);
      BindingContext::recordComponentEdit(objectUUID, modelRenderer);
    }
  }
}

ModelRendererBindings ModelRendererBindingsProvider::getBindings()
{
  return ModelRendererBindings {
    .getModelUUID = &bindGetModelUUID,
    .getTextureUUID = &bindGetTextureUUID,
    .getShouldRender = &bindGetShouldRender,
    .setModelUUID = &bindSetModelUUID,
    .setTextureUUID = &bindSetTextureUUID,
    .setShouldRender = &bindSetShouldRender,
    .has = &bindHas,
    .getTwoSided = &bindGetTwoSided,
    .setTwoSided = &bindSetTwoSided,
    .getTextureOffset = &bindGetTextureOffset,
    .setTextureOffset = &bindSetTextureOffset,
    .getTextureScale = &bindGetTextureScale,
    .setTextureScale = &bindSetTextureScale,
    .getTextureScrollSpeed = &bindGetTextureScrollSpeed,
    .setTextureScrollSpeed = &bindSetTextureScrollSpeed,
    .getAlphaCutoff = &bindGetAlphaCutoff,
    .setAlphaCutoff = &bindSetAlphaCutoff,
    .getHiddenFromOwnCamera = &bindGetHiddenFromOwnCamera,
    .setHiddenFromOwnCamera = &bindSetHiddenFromOwnCamera,
    .getVisibleToPlayers = &bindGetVisibleToPlayers,
    .setVisibleToPlayers = &bindSetVisibleToPlayers
  };
}

const char* ModelRendererBindingsProvider::bindGetModelUUID(const char* uuid)
{
  const auto modelRenderer = find(uuid);
  if (!modelRenderer)
  {
    return store("");
  }

  const auto modelUUID = modelRenderer->getModelUUID();
  return store(modelUUID.is_nil() ? "" : uuids::to_string(modelUUID));
}

const char* ModelRendererBindingsProvider::bindGetTextureUUID(const char* uuid)
{
  const auto modelRenderer = find(uuid);
  if (!modelRenderer)
  {
    return store("");
  }

  const auto textureUUID = modelRenderer->getTextureUUID();
  return store(textureUUID.is_nil() ? "" : uuids::to_string(textureUUID));
}

bool ModelRendererBindingsProvider::bindGetShouldRender(const char* uuid)
{
  const auto modelRenderer = find(uuid);
  if (!modelRenderer)
  {
    return false;
  }

  return modelRenderer->getShouldRender();
}

bool ModelRendererBindingsProvider::bindSetModelUUID(const char* uuid, const char* modelUUID)
{
  uuids::uuid objectUUID;
  const auto modelRenderer = find(uuid, &objectUUID);
  if (!modelRenderer)
  {
    return false;
  }

  uuids::uuid parsedAsset;
  if (!resolveAsset(modelUUID, AssetType::Model, parsedAsset))
  {
    return false;
  }

  modelRenderer->setModelUUID(parsedAsset);

  // Not covered by the per-tick state delta (Transform only), so replicate it like the editor's own
  // component edits: buffer it here (scripting can't reach the net layer) for the app to broadcast.
  BindingContext::recordComponentEdit(objectUUID, modelRenderer);

  return true;
}

bool ModelRendererBindingsProvider::bindSetTextureUUID(const char* uuid, const char* textureUUID)
{
  uuids::uuid objectUUID;
  const auto modelRenderer = find(uuid, &objectUUID);
  if (!modelRenderer)
  {
    return false;
  }

  uuids::uuid parsedAsset;
  if (!resolveAsset(textureUUID, AssetType::Texture, parsedAsset))
  {
    return false;
  }

  modelRenderer->setTextureUUID(parsedAsset);

  BindingContext::recordComponentEdit(objectUUID, modelRenderer);

  return true;
}

void ModelRendererBindingsProvider::bindSetShouldRender(const char* uuid, const bool shouldRender)
{
  uuids::uuid objectUUID;
  const auto modelRenderer = find(uuid, &objectUUID);
  if (!modelRenderer)
  {
    return;
  }

  modelRenderer->setShouldRender(shouldRender);

  BindingContext::recordComponentEdit(objectUUID, modelRenderer);
}

bool ModelRendererBindingsProvider::bindHas(const char* uuid)
{
  return find(uuid) != nullptr;
}

bool ModelRendererBindingsProvider::bindGetTwoSided(const char* uuid)
{
  const auto modelRenderer = find(uuid);

  return modelRenderer && modelRenderer->getTwoSided();
}

void ModelRendererBindingsProvider::bindSetTwoSided(const char* uuid, const bool twoSided)
{
  uuids::uuid objectUUID;
  const auto modelRenderer = find(uuid, &objectUUID);
  if (!modelRenderer || modelRenderer->getTwoSided() == twoSided)
  {
    return;
  }

  modelRenderer->setTwoSided(twoSided);

  BindingContext::recordComponentEdit(objectUUID, modelRenderer);
}

void ModelRendererBindingsProvider::bindGetTextureOffset(const char* uuid, float* x, float* y)
{
  readVector(uuid, &ModelRenderer::getTextureOffset, x, y);
}

void ModelRendererBindingsProvider::bindSetTextureOffset(const char* uuid, const float x, const float y)
{
  writeVector(uuid, &ModelRenderer::getTextureOffset, &ModelRenderer::setTextureOffset, { x, y });
}

void ModelRendererBindingsProvider::bindGetTextureScale(const char* uuid, float* x, float* y)
{
  readVector(uuid, &ModelRenderer::getTextureScale, x, y);
}

void ModelRendererBindingsProvider::bindSetTextureScale(const char* uuid, const float x, const float y)
{
  writeVector(uuid, &ModelRenderer::getTextureScale, &ModelRenderer::setTextureScale, { x, y });
}

void ModelRendererBindingsProvider::bindGetTextureScrollSpeed(const char* uuid, float* x, float* y)
{
  readVector(uuid, &ModelRenderer::getTextureScrollSpeed, x, y);
}

void ModelRendererBindingsProvider::bindSetTextureScrollSpeed(const char* uuid, const float x, const float y)
{
  writeVector(uuid, &ModelRenderer::getTextureScrollSpeed, &ModelRenderer::setTextureScrollSpeed, { x, y });
}

float ModelRendererBindingsProvider::bindGetAlphaCutoff(const char* uuid)
{
  const auto modelRenderer = find(uuid);

  return modelRenderer ? modelRenderer->getAlphaCutoff() : 0.0f;
}

void ModelRendererBindingsProvider::bindSetAlphaCutoff(const char* uuid, const float alphaCutoff)
{
  uuids::uuid objectUUID;
  const auto modelRenderer = find(uuid, &objectUUID);
  if (!modelRenderer)
  {
    return;
  }

  const auto before = modelRenderer->getAlphaCutoff();
  modelRenderer->setAlphaCutoff(alphaCutoff);

  if (modelRenderer->getAlphaCutoff() != before)
  {
    BindingContext::recordComponentEdit(objectUUID, modelRenderer);
  }
}

bool ModelRendererBindingsProvider::bindGetHiddenFromOwnCamera(const char* uuid)
{
  const auto modelRenderer = find(uuid);

  return modelRenderer && modelRenderer->getVisibility().hiddenFromOwnCamera;
}

uint64_t ModelRendererBindingsProvider::bindGetVisibleToPlayers(const char* uuid)
{
  const auto modelRenderer = find(uuid);

  return modelRenderer ? modelRenderer->getVisibility().visibleToPlayers : 0u;
}

void ModelRendererBindingsProvider::bindSetHiddenFromOwnCamera(const char* uuid, const bool hidden)
{
  writeVisibility(uuid, hidden, std::nullopt);
}

void ModelRendererBindingsProvider::bindSetVisibleToPlayers(const char* uuid, const uint64_t players)
{
  writeVisibility(uuid, std::nullopt, players);
}
