#include "EditorApp.h"
#include <InspectorPanel.h>
#include <ModelPreview.h>
#include <ObjectGUIManager.h>
#include <scenes/SceneManager.h>
#include <scenes/SceneAsset.h>
#include <objects/ObjectManager.h>
#include <objects/components/Component.h>
#include <RenderSystem.h>
#include <CursorGrab.h>
#include <InputCapture.h>
#include <InputFocus.h>
#include <KeyEventRecorder.h>
#include <InputView.h>
#include <PlayerSlots.h>
#include <Replication.h>
#include <PickClick.h>
#include <Selection.h>
#include <EditorTheme.h>
#include <KeybindDispatcher.h>
#include <ViewportGizmo.h>
#include <NetClient.h>
#include <VulkanEngine/VulkanEngine.h>
#include <VulkanEngine/components/imGui/ImGuiInstance.h>
#include <VulkanEngine/components/renderingManager/RenderingManager.h>
#include <VulkanEngine/components/renderingManager/View.h>
#include <VulkanEngine/components/renderingManager/renderer3D/Renderer3D.h>
#include <VulkanEngine/components/renderingManager/renderer3D/MousePicker.h>
#include <objects/Object.h>
#include <nlohmann/json.hpp>
#include <uuid.h>
#include <cstdint>
#include <optional>

void EditorApp::applyPick(const std::optional<uuids::uuid>& picked, const bool toggle) const
{
  // Written directly to the shared selection the object tree/inspector read. The result describes the frame
  // the pick was taken in, so the scene may have dropped the object (or been replaced) since.
  const auto selected = applyPickResult(*m_selection, picked, toggle, [this](const uuids::uuid& uuid)
  {
    const auto scene = m_sceneManager->getCurrentScene();

    return scene && scene->getObjectManager()->getObjectByUUID(uuid) != nullptr;
  });

  if (selected)
  {
    m_objectGUIManager->revealObject(*selected);
  }
}

void EditorApp::handlePicking()
{
  const auto scene = m_sceneManager->getCurrentScene();
  if (!scene)
  {
    return;
  }

  const auto window = m_renderer->getWindow();
  const bool pressed = window->buttonIsPressed(GLFW_MOUSE_BUTTON_LEFT);

  // A click on (or drag of) a gizmo handle neither re-picks nor clears the selection. Plain clicks are for
  // focusing the viewport and dragging gizmo handles, not picking - Ctrl gates every viewport selection change
  // so clicking around never loses the current selection. io.KeyCtrl/KeyShift (not raw GLFW key reads) so either
  // Ctrl/Shift key qualifies, matching the tree's own check and KeybindDispatcher's chord matching.
  const auto& io = ImGui::GetIO();
  const auto mousePicker = m_renderer->getRenderingManager()->getRenderer3D()->getMousePicker();

  PickClick click;
  click.pressed = pressed;
  click.wasPressed = m_mouseWasPressed;
  click.ctrl = io.KeyCtrl;
  click.sceneHovered = mousePicker->canMousePick();
  click.gizmoCaptured = m_viewportGizmo->capturesMouseAt({ io.MousePos.x, io.MousePos.y });
  click.toolOwnsMouse = m_terrainTool.active();
  click.otherViewHovered = m_particlePanelView.isHovered() || m_modelPreview->preview().isHovered();

  m_mouseWasPressed = pressed;

  if (!shouldRequestPick(click))
  {
    return;
  }

  // Shift is read now: the result arrives frames later, when the key may be up.
  const bool toggle = io.KeyShift;

  m_renderSystem->requestPick(*m_assetCache, [this, toggle](const std::optional<uuids::uuid>& picked)
  {
    applyPick(picked, toggle);
  });
}

void EditorApp::updateCursorLock()
{
  auto inputs = m_cursorGrab->readInputs(*m_sceneView);
  // A click in the scene view counts as focusing it, since the view reports focus only from the next frame.
  inputs.windowFocused = inputs.windowFocused && (m_sceneView->isFocused() || inputs.sceneClicked);
  // Ctrl+click picks an object.
  inputs.sceneClicked = inputs.sceneClicked && !ImGui::GetIO().KeyCtrl;
  inputs.wanted = m_cursorWanted;
  inputs.sceneRunning = m_sceneStatus == SceneStatus::running;

  const auto scene = m_sceneManager->getCurrentScene();
  inputs.throughPlayerCamera = scene && m_viewCameraObject
    && findPlayerCamera(*scene->getObjectManager(), m_playerSlot) == m_viewCameraObject;

  m_cursorLock.update(inputs);
  m_cursorGrab->set(m_cursorLock.isLocked());

  // A click with ImGui's mouse off lands on nothing, which would take focus from the scene view.
  if (m_cursorLock.isLocked())
  {
    ImGui::SetWindowFocus(m_sceneViewName.c_str());
  }
}

input::InputSnapshot EditorApp::captureGatedInput()
{
  const auto& io = ImGui::GetIO();

  // Don't let editor UI typing drive the game: while the UI owns the keyboard, report no keys. focused
  // stays true so this view never disables another connected view's input.
  input::InputSnapshot snapshot = input::capture(*m_renderer, m_keyEventRecorder->take());
  // Before the gate below, which would read as the left button being released.
  m_cursorLock.filterCapture(snapshot);
  m_keybindDispatcher->withholdChordKeys(snapshot.keys, snapshot.keyEvents);

  // Hovered covers the first frame of a click from another panel, before the view reports focus.
  const bool sceneFocused = m_sceneView->isFocused() || m_sceneView->isHovered();

  if (input::uiOwnsKeyboard(io.WantTextInput, io.WantCaptureKeyboard, sceneFocused))
  {
    snapshot.keys.clear();
    snapshot.keyEvents.clear();
  }

  // The mouse can't be gated on io.WantCaptureMouse: the viewport is itself an ImGui window, so that
  // flag is set whenever the cursor is over it, which would swallow the right-drag mouse-look a script
  // reads. Forward the mouse only while looking through a scene camera (in free-fly the right-drag is
  // the editor's own camera) and while the scene view is focused.
  const bool mouseDrivesGame = m_viewCameraObject.has_value()
                            && m_sceneView->isFocused();

  if (!mouseDrivesGame)
  {
    snapshot.mouseDeltaX = 0.0f;
    snapshot.mouseDeltaY = 0.0f;
    snapshot.scrollY = 0.0f;
    snapshot.buttons = 0;
  }

  // The same gate as the buttons: a free-fly or unfocused view carries no camera, so no ray can be cast.
  const auto rect = m_sceneView->getRect();
  const input::ViewRect viewRect{ rect.x, rect.y, rect.width, rect.height };
  input::setView(snapshot, io.MousePos.x, io.MousePos.y, viewRect,
                 mouseDrivesGame ? m_viewCameraObject : std::nullopt);

  if (m_cursorLock.isLocked())
  {
    const auto origin = ImGui::GetMainViewport()->Pos;
    input::pinToViewCenter(snapshot, viewRect, origin.x, origin.y);
  }

  return snapshot;
}

bool EditorApp::hasInputChanged(const input::InputSnapshot& snapshot) const
{
  const bool discreteChanged = !m_inputSent
    || snapshot.keys != m_lastInputKeys
    || snapshot.focused != m_lastInputFocused
    || snapshot.buttons != m_lastButtons
    || snapshot.mouseX != m_lastMouseX
    || snapshot.mouseY != m_lastMouseY
    || snapshot.view != m_lastView;

  const bool scrolled = snapshot.scrollY != 0.0f;
  // A locked cursor's position never changes, so its movement alone has to send.
  const bool moved = snapshot.mouseDeltaX != 0.0f || snapshot.mouseDeltaY != 0.0f;

  return !m_inputSent || discreteChanged || scrolled || moved || !snapshot.keyEvents.empty();
}

void EditorApp::sendInput()
{
  const input::InputSnapshot snapshot = captureGatedInput();

  if (!hasInputChanged(snapshot))
  {
    return;
  }

  m_lastInputKeys = snapshot.keys;
  m_lastInputFocused = snapshot.focused;
  m_lastButtons = snapshot.buttons;
  m_lastMouseX = snapshot.mouseX;
  m_lastMouseY = snapshot.mouseY;
  m_lastView = snapshot.view;
  m_inputSent = true;

  m_netClient->send(replication::buildInputState(input::toPayload(snapshot)));
}

void EditorApp::sendSceneControl(const net::SceneControlOp op, const std::optional<uuids::uuid>& sceneUUID)
{
  const auto commit = [this] { m_inspectorPanel->commitPendingEdit(); };
  const auto send = [this, op, &sceneUUID] {
    net::Message message(net::MessageType::sceneControl);
    message.write(op);

    if (sceneUUID)
    {
      showLoadedScene(*sceneUUID);
      message.writeString(uuids::to_string(*sceneUUID));
    }

    m_netClient->send(message);
  };

  if (requestSceneControl(op, m_playHistory, commit, send))
  {
    clearUndoRedoPending();
  }
}
