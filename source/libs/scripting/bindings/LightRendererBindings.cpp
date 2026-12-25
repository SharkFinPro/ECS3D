#include "LightRendererBindings.h"
#include "BindingContext.h"
#include <objects/Object.h>
#include <objects/ObjectManager.h>
#include <objects/components/Component.h>
#include <objects/components/LightRenderer.h>
#include <memory>
#include <string>

namespace {
  // The component's own setter can leave the value exactly where it found it - a non-finite input is
  // ignored outright, and a set to the value already there is a legitimate no-op - and neither case has
  // anything to replicate. Reads the getter before and after applying the setter and only records the
  // edit when they differ; an exact compare is correct here since this is detecting whether the setter
  // wrote at all, not comparing two independently computed values.
  template <typename Value, typename Apply>
  void applyAndRecordIfChanged(const uuids::uuid& objectUUID, const std::shared_ptr<LightRenderer>& lightRenderer,
                               Value (LightRenderer::*getter)() const, Apply apply)
  {
    const auto before = (lightRenderer.get()->*getter)();
    apply();
    const auto after = (lightRenderer.get()->*getter)();

    if (!(before == after))
    {
      // Not covered by the per-tick state delta (Transform only), so replicate it like the editor's own
      // component edits: buffer it here (scripting can't reach the net layer) for the app to broadcast.
      BindingContext::recordComponentEdit(objectUUID, lightRenderer);
    }
  }

  // Also hands back the parsed object uuid, so a setter that needs to record a replicated edit doesn't
  // have to re-parse the string it just resolved.
  std::shared_ptr<LightRenderer> find(const char* uuid, uuids::uuid* outObjectUUID = nullptr)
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

    const auto lightRenderer = object->getComponent<LightRenderer>(ComponentType::lightRenderer);
    if (lightRenderer && outObjectUUID)
    {
      *outObjectUUID = parsed.value();
    }

    return lightRenderer;
  }
}

LightRendererBindings LightRendererBindingsProvider::getBindings()
{
  return LightRendererBindings {
    .getIsSpotLight = &bindGetIsSpotLight,
    .getColor = &bindGetColor,
    .getAmbient = &bindGetAmbient,
    .getDiffuse = &bindGetDiffuse,
    .getSpecular = &bindGetSpecular,
    .getDirection = &bindGetDirection,
    .getConeAngle = &bindGetConeAngle,
    .setSpotLight = &bindSetSpotLight,
    .setColor = &bindSetColor,
    .setAmbient = &bindSetAmbient,
    .setDiffuse = &bindSetDiffuse,
    .setSpecular = &bindSetSpecular,
    .setDirection = &bindSetDirection,
    .setConeAngle = &bindSetConeAngle,
    .has = &bindHas,
    .getLightType = &bindGetLightType,
    .setLightType = &bindSetLightType,
    .getRange = &bindGetRange,
    .setRange = &bindSetRange,
    .getShadowDistance = &bindGetShadowDistance,
    .setShadowDistance = &bindSetShadowDistance,
    .getCastsShadows = &bindGetCastsShadows,
    .setCastsShadows = &bindSetCastsShadows,
    .getShadowSoftness = &bindGetShadowSoftness,
    .setShadowSoftness = &bindSetShadowSoftness
  };
}

bool LightRendererBindingsProvider::bindGetIsSpotLight(const char* uuid)
{
  const auto lightRenderer = find(uuid);
  if (!lightRenderer)
  {
    return false;
  }

  return lightRenderer->getLightType() == LightType::spot;
}

void LightRendererBindingsProvider::bindGetColor(const char* uuid, float* r, float* g, float* b)
{
  const auto lightRenderer = find(uuid);
  if (!lightRenderer)
  {
    return;
  }

  const auto color = lightRenderer->getColor();
  *r = color.x;
  *g = color.y;
  *b = color.z;
}

float LightRendererBindingsProvider::bindGetAmbient(const char* uuid)
{
  const auto lightRenderer = find(uuid);
  if (!lightRenderer)
  {
    return 0.0f;
  }

  return lightRenderer->getAmbient();
}

float LightRendererBindingsProvider::bindGetDiffuse(const char* uuid)
{
  const auto lightRenderer = find(uuid);
  if (!lightRenderer)
  {
    return 0.0f;
  }

  return lightRenderer->getDiffuse();
}

float LightRendererBindingsProvider::bindGetSpecular(const char* uuid)
{
  const auto lightRenderer = find(uuid);
  if (!lightRenderer)
  {
    return 0.0f;
  }

  return lightRenderer->getSpecular();
}

void LightRendererBindingsProvider::bindGetDirection(const char* uuid, float* x, float* y, float* z)
{
  const auto lightRenderer = find(uuid);
  if (!lightRenderer)
  {
    return;
  }

  const auto direction = lightRenderer->getDirection();
  *x = direction.x;
  *y = direction.y;
  *z = direction.z;
}

float LightRendererBindingsProvider::bindGetConeAngle(const char* uuid)
{
  const auto lightRenderer = find(uuid);
  if (!lightRenderer)
  {
    return 0.0f;
  }

  return lightRenderer->getConeAngle();
}

void LightRendererBindingsProvider::bindSetSpotLight(const char* uuid, const bool isSpotLight)
{
  uuids::uuid objectUUID;
  const auto lightRenderer = find(uuid, &objectUUID);
  if (!lightRenderer)
  {
    return;
  }

  // Only the spot/point pair is reachable through this bool: clearing it demotes a spot light to a point
  // light but leaves a point or directional light as it is.
  applyAndRecordIfChanged(objectUUID, lightRenderer, &LightRenderer::getLightType, [&] {
    if (isSpotLight)
    {
      lightRenderer->setLightType(LightType::spot);
    }
    else if (lightRenderer->getLightType() == LightType::spot)
    {
      lightRenderer->setLightType(LightType::point);
    }
  });
}

void LightRendererBindingsProvider::bindSetColor(const char* uuid, const float r, const float g, const float b)
{
  uuids::uuid objectUUID;
  const auto lightRenderer = find(uuid, &objectUUID);
  if (!lightRenderer)
  {
    return;
  }

  applyAndRecordIfChanged(objectUUID, lightRenderer, &LightRenderer::getColor,
                          [&] { lightRenderer->setColor({ r, g, b }); });
}

void LightRendererBindingsProvider::bindSetAmbient(const char* uuid, const float ambient)
{
  uuids::uuid objectUUID;
  const auto lightRenderer = find(uuid, &objectUUID);
  if (!lightRenderer)
  {
    return;
  }

  applyAndRecordIfChanged(objectUUID, lightRenderer, &LightRenderer::getAmbient,
                          [&] { lightRenderer->setAmbient(ambient); });
}

void LightRendererBindingsProvider::bindSetDiffuse(const char* uuid, const float diffuse)
{
  uuids::uuid objectUUID;
  const auto lightRenderer = find(uuid, &objectUUID);
  if (!lightRenderer)
  {
    return;
  }

  applyAndRecordIfChanged(objectUUID, lightRenderer, &LightRenderer::getDiffuse,
                          [&] { lightRenderer->setDiffuse(diffuse); });
}

void LightRendererBindingsProvider::bindSetSpecular(const char* uuid, const float specular)
{
  uuids::uuid objectUUID;
  const auto lightRenderer = find(uuid, &objectUUID);
  if (!lightRenderer)
  {
    return;
  }

  applyAndRecordIfChanged(objectUUID, lightRenderer, &LightRenderer::getSpecular,
                          [&] { lightRenderer->setSpecular(specular); });
}

void LightRendererBindingsProvider::bindSetDirection(const char* uuid, const float x, const float y, const float z)
{
  uuids::uuid objectUUID;
  const auto lightRenderer = find(uuid, &objectUUID);
  if (!lightRenderer)
  {
    return;
  }

  applyAndRecordIfChanged(objectUUID, lightRenderer, &LightRenderer::getDirection,
                          [&] { lightRenderer->setDirection({ x, y, z }); });
}

void LightRendererBindingsProvider::bindSetConeAngle(const char* uuid, const float coneAngle)
{
  uuids::uuid objectUUID;
  const auto lightRenderer = find(uuid, &objectUUID);
  if (!lightRenderer)
  {
    return;
  }

  applyAndRecordIfChanged(objectUUID, lightRenderer, &LightRenderer::getConeAngle,
                          [&] { lightRenderer->setConeAngle(coneAngle); });
}

int LightRendererBindingsProvider::bindGetLightType(const char* uuid)
{
  const auto lightRenderer = find(uuid);
  if (!lightRenderer)
  {
    return static_cast<int>(LightType::point);
  }

  return static_cast<int>(lightRenderer->getLightType());
}

float LightRendererBindingsProvider::bindGetRange(const char* uuid)
{
  const auto lightRenderer = find(uuid);
  if (!lightRenderer)
  {
    return 0.0f;
  }

  return lightRenderer->getRange();
}

float LightRendererBindingsProvider::bindGetShadowDistance(const char* uuid)
{
  const auto lightRenderer = find(uuid);
  if (!lightRenderer)
  {
    return 0.0f;
  }

  return lightRenderer->getShadowDistance();
}

bool LightRendererBindingsProvider::bindGetCastsShadows(const char* uuid)
{
  const auto lightRenderer = find(uuid);
  if (!lightRenderer)
  {
    return false;
  }

  return lightRenderer->getCastsShadows();
}

float LightRendererBindingsProvider::bindGetShadowSoftness(const char* uuid)
{
  const auto lightRenderer = find(uuid);
  if (!lightRenderer)
  {
    return 0.0f;
  }

  return lightRenderer->getShadowSoftness();
}

void LightRendererBindingsProvider::bindSetLightType(const char* uuid, const int type)
{
  if (type < static_cast<int>(LightType::point) || type > static_cast<int>(LightType::directional))
  {
    return;
  }

  uuids::uuid objectUUID;
  const auto lightRenderer = find(uuid, &objectUUID);
  if (!lightRenderer)
  {
    return;
  }

  applyAndRecordIfChanged(objectUUID, lightRenderer, &LightRenderer::getLightType,
                          [&] { lightRenderer->setLightType(static_cast<LightType>(type)); });
}

void LightRendererBindingsProvider::bindSetRange(const char* uuid, const float range)
{
  uuids::uuid objectUUID;
  const auto lightRenderer = find(uuid, &objectUUID);
  if (!lightRenderer)
  {
    return;
  }

  applyAndRecordIfChanged(objectUUID, lightRenderer, &LightRenderer::getRange,
                          [&] { lightRenderer->setRange(range); });
}

void LightRendererBindingsProvider::bindSetShadowDistance(const char* uuid, const float distance)
{
  uuids::uuid objectUUID;
  const auto lightRenderer = find(uuid, &objectUUID);
  if (!lightRenderer)
  {
    return;
  }

  applyAndRecordIfChanged(objectUUID, lightRenderer, &LightRenderer::getShadowDistance,
                          [&] { lightRenderer->setShadowDistance(distance); });
}

void LightRendererBindingsProvider::bindSetCastsShadows(const char* uuid, const bool castsShadows)
{
  uuids::uuid objectUUID;
  const auto lightRenderer = find(uuid, &objectUUID);
  if (!lightRenderer)
  {
    return;
  }

  applyAndRecordIfChanged(objectUUID, lightRenderer, &LightRenderer::getCastsShadows,
                          [&] { lightRenderer->setCastsShadows(castsShadows); });
}

void LightRendererBindingsProvider::bindSetShadowSoftness(const char* uuid, const float softness)
{
  uuids::uuid objectUUID;
  const auto lightRenderer = find(uuid, &objectUUID);
  if (!lightRenderer)
  {
    return;
  }

  applyAndRecordIfChanged(objectUUID, lightRenderer, &LightRenderer::getShadowSoftness,
                          [&] { lightRenderer->setShadowSoftness(softness); });
}

bool LightRendererBindingsProvider::bindHas(const char* uuid)
{
  return find(uuid) != nullptr;
}
