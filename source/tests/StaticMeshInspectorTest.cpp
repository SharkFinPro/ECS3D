#include <gtest/gtest.h>

#include "ObjectManagerFixtures.h"
#include "TestScene.h"
#include <ComponentEditor.h>
#include <MixedFields.h>
#include <ObjectInspector.h>
#include <Protocol.h>
#include <Replication.h>
#include <RingBufferSink.h>
#include <SceneControlRequest.h>
#include <UnsavedChanges.h>
#include <objects/Object.h>
#include <objects/ObjectManager.h>
#include <objects/components/collisions/StaticMeshCollider.h>
#include <Log.h>
#include <edits/PlaySessionHistory.h>
#include <glm/vec3.hpp>
#include <imgui.h>
#include <nlohmann/json.hpp>

#include <algorithm>
#include <cstddef>
#include <cstdio>
#include <map>
#include <memory>
#include <string>
#include <vector>

namespace {
  std::shared_ptr<StaticMeshCollider> meshColliderOf(const std::shared_ptr<Object>& object)
  {
    return std::dynamic_pointer_cast<StaticMeshCollider>(object->getComponent<Collider>(ComponentType::collider));
  }

  class StaticMeshInspectorTest : public testing::Test {
  protected:
    void SetUp() override
    {
      m_context = ImGui::CreateContext();
      ImGuiIO& io = ImGui::GetIO();
      io.IniFilename = nullptr;
      io.LogFilename = nullptr;
      io.DisplaySize = ImVec2(800.0f, 900.0f);
      io.DeltaTime = 1.0f / 60.0f;
      io.BackendFlags |= ImGuiBackendFlags_RendererHasTextures;

      // Stands in for the real handler: a value to drag and a box to tick.
      m_editor->registerHandler("Static Mesh Collider",
        [this](const std::shared_ptr<Component>& component, const MixedFields& mixed) {
          const auto collider = std::static_pointer_cast<StaticMeshCollider>(component);
          bool edited = false;

          m_drags[collider.get()] = ImGui::GetCursorScreenPos();
          glm::vec3 position = collider->getLocalPosition();
          if (ImGui::DragFloat("Position", &position.x, 0.1f))
          {
            collider->setPosition(position);
            edited = mixed.edited("position");
          }

          m_boxes[collider.get()] = ImGui::GetCursorScreenPos();
          bool outline = collider->getRenderCollider();
          if (ImGui::Checkbox("Outline", &outline))
          {
            collider->setRenderCollider(outline);
            edited = mixed.edited("renderCollider");
          }

          return edited;
        });

      m_inspector.setEditCallback([this](const uuids::uuid& uuid, const std::shared_ptr<Component>& component) {
        ++m_sends;
        m_bytes += replication::buildComponentEdit(uuid, component).size();
        m_sent[uuid] = component->serialize();
      });
      m_inspector.setEditCommittedCallback(
        [this](const uuids::uuid&, const nlohmann::json& before, const nlohmann::json& after) {
          m_committed.push_back({ before, after });
        });
      m_inspector.setMultiEditCommittedCallback([this](std::vector<edits::EditCommand> commands) {
        m_commands = std::move(commands);
      });
      m_inspector.setEditHeldCallback([this] { m_unsaved.beginUncommittedEdit(); });
      m_inspector.setGestureEndedCallback([this] { m_unsaved.endUncommittedEdit(); });
      Log::addSink(m_log);
    }

    void TearDown() override
    {
      Log::removeSink(m_log);
      ImGui::DestroyContext(m_context);
    }

    // A grid of cells by cells squares; with none, a collider without a mesh.
    std::shared_ptr<Object> addCollider(const std::string& name, const int cells, const float height = 0.0f)
    {
      auto object = objectManagerFixtures::addObject(m_scene, name);
      auto collider = std::make_shared<StaticMeshCollider>();
      std::vector<glm::vec3> positions;
      std::vector<uint32_t> indices;
      for (int z = 0; z <= cells && cells > 0; ++z)
      {
        for (int x = 0; x <= cells; ++x)
        {
          positions.emplace_back(static_cast<float>(x), height, static_cast<float>(z));
        }
      }
      for (int z = 0; z < cells; ++z)
      {
        for (int x = 0; x < cells; ++x)
        {
          const auto a = static_cast<uint32_t>(z * (cells + 1) + x);
          const auto b = a + static_cast<uint32_t>(cells) + 1;
          indices.insert(indices.end(), { a, b, a + 1, a + 1, b, b + 1 });
        }
      }
      if (cells > 0)
      {
        EXPECT_TRUE(collider->setMesh(std::move(positions), std::move(indices)));
      }
      object->addComponent(collider);
      return object;
    }

    void renderFrame()
    {
      ImGui::NewFrame();
      ImGui::SetNextWindowPos(ImVec2(0.0f, 0.0f), ImGuiCond_Always);
      ImGui::SetNextWindowSize(ImVec2(400.0f, 800.0f), ImGuiCond_Always);
      ImGui::Begin("Inspector");
      if (m_shown.size() == 1)
      {
        m_inspector.display(m_shown.front());
      }
      else
      {
        m_inspector.displayMulti(m_shown);
      }
      ImGui::End();
      ImGui::Render();
    }

    void show(const std::vector<std::shared_ptr<Object>>& objects)
    {
      m_shown = objects;
      for (int i = 0; i < 3; ++i)
      {
        renderFrame();
      }
    }

    void mouse(const ImVec2& at, const bool down)
    {
      ImGui::GetIO().AddMousePosEvent(at.x, at.y);
      ImGui::GetIO().AddMouseButtonEvent(ImGuiMouseButton_Left, down);
      renderFrame();
    }

    [[nodiscard]] std::ptrdiff_t droppedWarnings() const
    {
      return std::ranges::count_if(m_log->snapshot(), [](const auto& entry) {
        return entry.level == LogLevel::warn && entry.message.contains("was dropped");
      });
    }

    void recordInto(edits::PlaySessionHistory& history)
    {
      m_inspector.setEditCommittedCallback(
        [&history](const uuids::uuid& uuid, const nlohmann::json& before, const nlohmann::json& after) {
          history.current().record(edits::EditCommand::componentEdit(uuid, before, after));
        });
    }

    ImVec2 dragBack(ImVec2 at, const int frames)
    {
      for (int i = 0; i < frames; ++i)
      {
        at.x -= 3.0f;
        mouse(at, true);
      }
      return at;
    }

    // Holds the drag widget and moves it, a frame for each step. Returns where the mouse is.
    ImVec2 startDrag(const int frames)
    {
      const ImVec2 widget = m_drags.at(meshColliderOf(m_shown.front()).get());
      ImVec2 at(widget.x + 30.0f, widget.y + 8.0f);
      mouse(at, false);
      mouse(at, true);
      for (int i = 0; i < frames; ++i)
      {
        at.x += 3.0f;
        mouse(at, true);
      }
      return at;
    }

    void release(const ImVec2& at)
    {
      mouse(at, false);
      renderFrame();
      renderFrame();
    }

    void tickBox()
    {
      const ImVec2 box = m_boxes.at(meshColliderOf(m_shown.front()).get());
      const ImVec2 at(box.x + 8.0f, box.y + 8.0f);
      mouse(at, false);
      mouse(at, true);
      release(at);
    }

    struct Commit {
      nlohmann::json before;
      nlohmann::json after;
    };

    ImGuiContext* m_context = nullptr;
    fixtures::Scene m_scene;
    std::shared_ptr<ComponentEditor> m_editor = std::make_shared<ComponentEditor>();
    ObjectInspector m_inspector{ m_editor };
    std::vector<std::shared_ptr<Object>> m_shown;
    std::map<const Component*, ImVec2> m_drags;
    std::map<const Component*, ImVec2> m_boxes;

    int m_sends = 0;
    std::size_t m_bytes = 0;
    std::map<uuids::uuid, nlohmann::json> m_sent;
    std::vector<Commit> m_committed;
    std::vector<edits::EditCommand> m_commands;
    UnsavedChanges m_unsaved;
    std::shared_ptr<RingBufferSink> m_log = std::make_shared<RingBufferSink>();
  };
}

TEST_F(StaticMeshInspectorTest, ADragOfAMeshColliderIsSentOnceWhenItEnds)
{
  const auto room = addCollider("Room", 2);
  show({ room });
  const auto before = meshColliderOf(room)->serialize();

  const ImVec2 at = startDrag(30);
  EXPECT_NE(meshColliderOf(room)->serialize(), before);
  EXPECT_EQ(m_sends, 0);
  EXPECT_TRUE(m_inspector.hasUnsentEdit());

  release(at);
  const auto after = meshColliderOf(room)->serialize();
  EXPECT_EQ(m_sends, 1);
  EXPECT_EQ(m_sent[room->getUUID()], after);
  EXPECT_FALSE(m_inspector.hasUnsentEdit());

  // The history gets the whole component, mesh text and all.
  ASSERT_EQ(m_committed.size(), 1u);
  EXPECT_EQ(m_committed.front().before, before);
  EXPECT_EQ(m_committed.front().after, after);
}

TEST_F(StaticMeshInspectorTest, AColliderWithoutAMeshIsStillSentEveryFrame)
{
  const auto empty = addCollider("Empty", 0);
  show({ empty });

  release(startDrag(30));

  EXPECT_GT(m_sends, 20);
  EXPECT_EQ(m_committed.size(), 1u);
}

TEST_F(StaticMeshInspectorTest, ADragBackToTheStartSendsNothing)
{
  const auto room = addCollider("Room", 2);
  show({ room });

  const ImVec2 at = dragBack(startDrag(10), 10);
  EXPECT_TRUE(m_unsaved.isDirty(0));
  release(at);

  EXPECT_FALSE(m_unsaved.isDirty(0));
  EXPECT_EQ(droppedWarnings(), 0);

  EXPECT_EQ(m_sends, 0);
  EXPECT_TRUE(m_committed.empty());
  EXPECT_FALSE(m_inspector.hasUnsentEdit());
}

TEST_F(StaticMeshInspectorTest, ATickIsSentOnce)
{
  const auto room = addCollider("Room", 2);
  show({ room });

  tickBox();

  EXPECT_TRUE(meshColliderOf(room)->getRenderCollider());
  EXPECT_EQ(m_sends, 1);
  EXPECT_EQ(m_committed.size(), 1u);
}

TEST_F(StaticMeshInspectorTest, ASelectionDragIsSentOncePerObjectAndUndoesWithEachMesh)
{
  const auto first = addCollider("First", 2);
  const auto second = addCollider("Second", 2, 1.0f);
  const std::vector objects{ first, second };
  show(objects);
  const auto firstBefore = meshColliderOf(first)->serialize();
  const auto secondBefore = meshColliderOf(second)->serialize();

  const ImVec2 at = startDrag(30);
  EXPECT_EQ(m_sends, 0);
  EXPECT_TRUE(m_inspector.hasUnsentEdit());

  release(at);
  EXPECT_EQ(m_sends, 2);
  EXPECT_EQ(m_sent[second->getUUID()], meshColliderOf(second)->serialize());

  ASSERT_EQ(m_commands.size(), 2u);
  for (const auto& command : m_commands)
  {
    replication::applyComponentEdit(*m_scene.objectManager, command.buildUndoMessage(*m_scene.objectManager));
  }
  EXPECT_EQ(meshColliderOf(first)->serialize(), firstBefore);
  EXPECT_EQ(meshColliderOf(second)->serialize(), secondBefore);
}

TEST_F(StaticMeshInspectorTest, AColliderRemovedMidDragIsNeitherSentNorRecorded)
{
  const auto room = addCollider("Room", 2);
  show({ room });

  const ImVec2 at = startDrag(10);
  room->removeComponent(meshColliderOf(room));
  renderFrame();
  release(at);

  EXPECT_EQ(m_sends, 0);
  EXPECT_TRUE(m_committed.empty());
  EXPECT_FALSE(m_unsaved.isDirty(0));
  EXPECT_EQ(droppedWarnings(), 1);
}

TEST_F(StaticMeshInspectorTest, ASelectionReplacedMidDragWarnsOnce)
{
  const auto first = addCollider("First", 2);
  const auto second = addCollider("Second", 2, 1.0f);
  show({ first, second });

  const ImVec2 at = startDrag(10);
  first->removeComponent(meshColliderOf(first));
  second->removeComponent(meshColliderOf(second));
  m_inspector.commitPendingEdit();

  EXPECT_EQ(droppedWarnings(), 1);
  EXPECT_EQ(m_sends, 0);
  static_cast<void>(at);
}

TEST_F(StaticMeshInspectorTest, AHeldDragIsAnUnsavedChange)
{
  const auto room = addCollider("Room", 2);
  show({ room });
  EXPECT_FALSE(m_unsaved.isDirty(0));

  static_cast<void>(startDrag(5));

  EXPECT_TRUE(m_unsaved.isDirty(0));
}

TEST_F(StaticMeshInspectorTest, AStartSendsAHeldDragAndRecordsItBeforeTheHistoriesSwap)
{
  const auto room = addCollider("Room", 2);
  show({ room });
  edits::PlaySessionHistory history;
  static_cast<void>(history.observeStatus(SceneStatus::stopped));
  const auto authored = history.authoredPosition();
  recordInto(history);

  static_cast<void>(startDrag(5));
  int sendsAtControl = -1;
  const bool swapped = requestSceneControl(net::SceneControlOp::start, history,
    [this] { m_inspector.commitPendingEdit(); }, [&] { sendsAtControl = m_sends; });

  EXPECT_TRUE(swapped);
  EXPECT_EQ(sendsAtControl, 1);
  EXPECT_NE(history.authoredPosition(), authored);
  EXPECT_FALSE(history.current().canUndo());
}

TEST_F(StaticMeshInspectorTest, AStopSendsAHeldDragAheadOfItself)
{
  const auto room = addCollider("Room", 2);
  show({ room });
  edits::PlaySessionHistory history;
  static_cast<void>(history.observeStatus(SceneStatus::running));
  recordInto(history);

  static_cast<void>(startDrag(5));
  int sendsAtControl = -1;
  static_cast<void>(requestSceneControl(net::SceneControlOp::stop, history,
    [this] { m_inspector.commitPendingEdit(); }, [&] { sendsAtControl = m_sends; }));

  EXPECT_EQ(sendsAtControl, 1);
}

TEST_F(StaticMeshInspectorTest, AHeldDragIsSentAsItIsRecorded)
{
  const auto room = addCollider("Room", 2);
  show({ room });

  const ImVec2 at = startDrag(10);
  meshColliderOf(room)->setRenderCollider(true);
  release(at);

  ASSERT_EQ(m_committed.size(), 1u);
  EXPECT_EQ(m_sends, 1);
  EXPECT_EQ(m_sent[room->getUUID()], m_committed.front().after);
  EXPECT_EQ(meshColliderOf(room)->serialize(), m_committed.front().after);
}

TEST_F(StaticMeshInspectorTest, BouncinessAndMaterialOfAMeshAreSentOncePerGestureAndUndoneInOneStep)
{
  const auto material = uuids::uuid::from_string("bbbbbbbb-0000-0000-0000-000000000003").value();
  m_editor->registerHandler("Static Mesh Collider",
    [this, material](const std::shared_ptr<Component>& component, const MixedFields& mixed) {
      const auto collider = std::static_pointer_cast<StaticMeshCollider>(component);
      bool edited = false;

      m_drags[collider.get()] = ImGui::GetCursorScreenPos();
      float bounciness = collider->getBounciness();
      if (ImGui::DragFloat("Bounciness", &bounciness, 0.01f))
      {
        collider->setBounciness(bounciness);
        edited = mixed.edited("bounciness");
      }

      m_boxes[collider.get()] = ImGui::GetCursorScreenPos();
      bool assigned = !collider->getMaterial().is_nil();
      if (ImGui::Checkbox("Material", &assigned))
      {
        collider->setMaterial(assigned ? material : uuids::uuid{});
        edited = mixed.edited("material");
      }

      return edited;
    });
  const auto room = addCollider("Room", 2);
  show({ room });

  const auto expectOneStep = [&](const nlohmann::json& before)
  {
    const auto after = meshColliderOf(room)->serialize();
    EXPECT_NE(after, before);
    EXPECT_EQ(m_sends, 1);
    ASSERT_EQ(m_committed.size(), 1u);
    const auto command = edits::EditCommand::componentEdit(room->getUUID(), m_committed.front().before,
                                                           m_committed.front().after);
    replication::applyComponentEdit(*m_scene.objectManager, command.buildUndoMessage(*m_scene.objectManager));
    EXPECT_EQ(meshColliderOf(room)->serialize(), before);
    m_sends = 0;
    m_committed.clear();
    show({ room });
  };

  auto before = meshColliderOf(room)->serialize();
  const ImVec2 at = startDrag(20);
  EXPECT_EQ(m_sends, 0);
  release(at);
  expectOneStep(before);

  before = meshColliderOf(room)->serialize();
  tickBox();
  expectOneStep(before);
}

TEST_F(StaticMeshInspectorTest, DISABLED_DragBytes)
{
  const auto room = addCollider("Room", 224);
  show({ room });

  release(startDrag(60));

  std::printf("%d sends, %zu bytes for a drag of 60 frames\n", m_sends, m_bytes);
}
