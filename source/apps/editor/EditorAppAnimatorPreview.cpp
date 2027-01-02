#include "EditorApp.h"
#include <RenderSystem.h>
#include <Selection.h>
#include <imgui.h>
#include <objects/ObjectManager.h>

void EditorApp::updateAnimatorPreview(const ObjectManager& objectManager)
{
  const auto facts = AnimatorPreview::factsFor(*m_assetRegistry, objectManager, m_selection->objectUUID(),
                                               m_sceneStatus == SceneStatus::stopped);

  m_animatorPreview.update(facts, ImGui::GetIO().DeltaTime);
  m_renderSystem->setAnimationPreview(m_animatorPreview.shown());
}
