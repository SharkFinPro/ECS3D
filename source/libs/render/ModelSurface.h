#ifndef MODELSURFACE_H
#define MODELSURFACE_H

#include <objects/components/ModelRenderer.h>

// Templated so the test suite can use it without the engine. The engine accumulates the scroll per render object, so
// its phase is this view's own.
template <typename RenderObject>
void pushModelSurface(RenderObject& renderObject, const ModelRenderer& modelRenderer)
{
  renderObject.setTwoSided(modelRenderer.getTwoSided());
  renderObject.setAlphaCutoff(modelRenderer.getAlphaCutoff());
  renderObject.setTextureOffset(modelRenderer.getTextureOffset());
  renderObject.setTextureScale(modelRenderer.getTextureScale());
  renderObject.setTextureScroll(modelRenderer.getTextureScrollSpeed());
}

#endif //MODELSURFACE_H
