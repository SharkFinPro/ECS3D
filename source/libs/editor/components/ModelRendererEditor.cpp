#include "ModelRendererEditor.h"
#include "AssetSlot.h"
#include "PlayerVisibilityRows.h"
#include "../ComponentEditor.h"
#include "../AssetDragDrop.h"
#include "../GuiComponents.h"
#include "../MixedFields.h"
#include <objects/components/ModelRenderer.h>
#include <imgui.h>
#include <memory>
#include <utility>

namespace {
  bool drawSurfaceRows(ModelRenderer& modelRenderer, const MixedFields& mixed)
  {
    bool edited = false;

    bool twoSided = modelRenderer.getTwoSided();
    if (gc::accentCheckbox("Two Sided", &twoSided, mixed.contains("twoSided")))
    {
      modelRenderer.setTwoSided(twoSided);
      edited = mixed.edited("twoSided");
    }

    float alphaCutoff = modelRenderer.getAlphaCutoff();
    if (gc::accentSlider("Alpha Cutoff", &alphaCutoff, 0.0f, 1.0f, mixed.contains("alphaCutoff")))
    {
      modelRenderer.setAlphaCutoff(alphaCutoff);
      edited = mixed.edited("alphaCutoff");
    }

    glm::vec2 offset = modelRenderer.getTextureOffset();
    if (gc::xyGuiBoxed("Texture Offset", &offset.x, &offset.y, 0.01f, mixed.contains("textureOffset")))
    {
      modelRenderer.setTextureOffset(offset);
      edited = mixed.edited("textureOffset");
    }

    glm::vec2 scale = modelRenderer.getTextureScale();
    if (gc::xyGuiBoxed("Texture Scale", &scale.x, &scale.y, 0.01f, mixed.contains("textureScale")))
    {
      modelRenderer.setTextureScale(scale);
      edited = mixed.edited("textureScale");
    }

    glm::vec2 speed = modelRenderer.getTextureScrollSpeed();
    if (gc::xyGuiBoxed("Scroll Speed", &speed.x, &speed.y, 0.01f, mixed.contains("textureScrollSpeed")))
    {
      modelRenderer.setTextureScrollSpeed(speed);
      edited = mixed.edited("textureScrollSpeed");
    }

    return edited;
  }
}

void registerModelRendererEditor(ComponentEditor& componentEditor,
                                 std::shared_ptr<GpuAssetCache> assetCache,
                                 const AssetRegistry* assetRegistry)
{
  componentEditor.registerHandler("Model Renderer",
    [cache = std::move(assetCache), registry = assetRegistry](const std::shared_ptr<Component>& component,
                                                               const MixedFields& mixed) -> bool {
    const auto modelRenderer = std::dynamic_pointer_cast<ModelRenderer>(component);
    if (!modelRenderer)
    {
      return false;
    }

    bool edited = false;

    if (ComponentEditor::displayHeader(component))
    {
      bool shouldRender = modelRenderer->getShouldRender();

      if (gc::accentCheckbox("Render", &shouldRender, mixed.contains("shouldRender")))
      {
        modelRenderer->setShouldRender(shouldRender);
        edited = mixed.edited("shouldRender");
      }

      float reflectivity = modelRenderer->getReflectivity();
      if (gc::accentSlider("Reflectivity", &reflectivity, 0.0f, 1.0f, mixed.contains("reflectivity")))
      {
        modelRenderer->setReflectivity(reflectivity);
        edited = mixed.edited("reflectivity");
      }

      float refractivity = modelRenderer->getRefractivity();
      if (gc::accentSlider("Refractivity", &refractivity, 0.0f, 1.0f, mixed.contains("refractivity")))
      {
        modelRenderer->setRefractivity(refractivity);
        edited = mixed.edited("refractivity");
      }

      float indexOfRefraction = modelRenderer->getIndexOfRefraction();
      if (gc::accentSlider("Index of refraction", &indexOfRefraction, ModelRenderer::minimumIndexOfRefraction,
                           ModelRenderer::maximumIndexOfRefraction, mixed.contains("indexOfRefraction")))
      {
        modelRenderer->setIndexOfRefraction(indexOfRefraction);
        edited = mixed.edited("indexOfRefraction");
      }

      ImGui::TextDisabled("Refraction shows only with ray tracing on.");

      ImGui::Spacing();

      edited |= drawSurfaceRows(*modelRenderer, mixed);

      auto visibility = modelRenderer->getVisibility();
      const bool visibilityEdited = drawPlayerVisibilityRows(visibility, mixed);
      if (visibilityEdited)
      {
        modelRenderer->setVisibility(visibility);
      }
      edited |= visibilityEdited;

      ImGui::Spacing();

      // Drag an asset out of the AssetBrowserPanel onto these slots to assign it.
      uuids::uuid dropped;

      const AssetSlotStyle modelSlot{ "modelSlot", "Model", assetDragDrop::model, false,
                                      gc::SecIcon::model, theme::modelPurple };
      if (drawAssetSlot(cache, registry, modelSlot, modelRenderer->getModelUUID(), dropped))
      {
        modelRenderer->setModelUUID(dropped);
        edited = mixed.edited("modelUUID");
      }

      const AssetSlotStyle textureSlot{ "textureSlot", "Texture", assetDragDrop::texture, true,
                                        gc::SecIcon::image, theme::accent };
      if (drawAssetSlot(cache, registry, textureSlot, modelRenderer->getTextureUUID(), dropped))
      {
        modelRenderer->setTextureUUID(dropped);
        edited = mixed.edited("textureUUID");
      }

      const AssetSlotStyle specularSlot{ "specularSlot", "Specular Map", assetDragDrop::texture, true,
                                         gc::SecIcon::image, theme::accent };
      if (drawAssetSlot(cache, registry, specularSlot, modelRenderer->getSpecularMapUUID(), dropped))
      {
        modelRenderer->setSpecularMapUUID(dropped);
        edited = mixed.edited("specularMapUUID");
      }
    }

    return edited;
  });
}
