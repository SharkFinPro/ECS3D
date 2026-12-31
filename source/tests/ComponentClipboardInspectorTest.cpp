#include <gtest/gtest.h>

#include "ObjectManagerFixtures.h"
#include "RingBufferSink.h"
#include "TestScene.h"
#include <ClipboardText.h>
#include <ComponentClipboard.h>
#include <ComponentEditor.h>
#include <Log.h>
#include <ObjectInspector.h>
#include <objects/Object.h>
#include <objects/components/RigidBody.h>
#include <imgui.h>
#include <imgui_internal.h>
#include <nlohmann/json.hpp>

#include <algorithm>
#include <cstddef>
#include <map>
#include <memory>
#include <string>
#include <vector>

namespace {
  constexpr int copyItem = 0;
  constexpr int pasteItem = 1;

  class ComponentClipboardInspectorTest : public testing::Test {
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

      ImGuiPlatformIO& platform = ImGui::GetPlatformIO();
      platform.Platform_ClipboardUserData = &m_clipboard;
      platform.Platform_SetClipboardTextFn = [](ImGuiContext*, const char* text) {
        *static_cast<std::string*>(ImGui::GetPlatformIO().Platform_ClipboardUserData) = text;
      };
      platform.Platform_GetClipboardTextFn = [](ImGuiContext*) {
        return static_cast<std::string*>(ImGui::GetPlatformIO().Platform_ClipboardUserData)->c_str();
      };

      // Only Rigid Body has a handler, so the Transform draws nothing.
      m_editor->registerHandler("Rigid Body", [this](const std::shared_ptr<Component>& component, const MixedFields&) {
        m_headers[component.get()] = ImGui::GetCursorScreenPos();
        static_cast<void>(ComponentEditor::displayHeader(component));
        return false;
      });

      m_inspector.setEditCallback([this](const uuids::uuid&, const std::shared_ptr<Component>&) { ++m_edits; });
      m_inspector.setEditCommittedCallback(
        [this](const uuids::uuid& uuid, const nlohmann::json& before, const nlohmann::json& after) {
          m_committed.push_back({ uuid, before, after });
        });
      m_inspector.setMultiEditCommittedCallback([this](const std::vector<edits::EditCommand>& commands) {
        m_multiCommits.push_back(commands.size());
      });
      m_inspector.setGestureEndedCallback([this] { ++m_gesturesEnded; });

      Log::addSink(m_sink);
    }

    void TearDown() override
    {
      Log::removeSink(m_sink);
      ImGui::DestroyContext(m_context);
    }

    std::shared_ptr<Object> addBody(const std::string& name, const float mass)
    {
      auto object = objectManagerFixtures::addObject(m_scene, name);
      fixtures::addRigidBody(object)->setMass(mass);
      return object;
    }

    static std::shared_ptr<RigidBody> bodyOf(const std::shared_ptr<Object>& object)
    {
      return object->getComponent<RigidBody>(ComponentType::rigidBody);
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

    void click(const ImVec2& at, const ImGuiMouseButton button = ImGuiMouseButton_Left)
    {
      ImGui::GetIO().AddMousePosEvent(at.x, at.y);
      renderFrame();
      ImGui::GetIO().AddMouseButtonEvent(button, true);
      renderFrame();
      ImGui::GetIO().AddMouseButtonEvent(button, false);
      renderFrame();
      renderFrame();
    }

    void rightClickHeader()
    {
      const ImVec2 header = m_headers.at(bodyOf(m_shown.front()).get());
      click(ImVec2(header.x + 60.0f, header.y + 18.0f), ImGuiMouseButton_Right);
    }

    [[nodiscard]] bool menuOpen() const
    {
      return !m_context->OpenPopupStack.empty();
    }

    void chooseMenuItem(const int index)
    {
      ASSERT_TRUE(menuOpen());
      const ImGuiWindow* popup = m_context->OpenPopupStack.back().Window;
      const ImGuiStyle& style = ImGui::GetStyle();
      const float rowHeight = m_context->FontSize + style.ItemSpacing.y;
      click(ImVec2(popup->Pos.x + style.WindowPadding.x + 10.0f,
                   popup->Pos.y + style.WindowPadding.y + rowHeight * static_cast<float>(index)
                     + m_context->FontSize * 0.5f));
    }

    void pasteOntoShown()
    {
      rightClickHeader();
      chooseMenuItem(pasteItem);
    }

    void copyMass(const float mass)
    {
      RigidBody source;
      source.setMass(mass);
      m_clipboard = componentClipboard::copyText(source).value();
    }

    [[nodiscard]] std::ptrdiff_t warnings() const
    {
      const auto entries = m_sink->snapshot();
      return std::ranges::count_if(entries, [](const LogEntry& entry) { return entry.level == LogLevel::warn; });
    }

    [[nodiscard]] bool nothingReported() const
    {
      return m_edits == 0 && m_committed.empty() && m_multiCommits.empty() && m_gesturesEnded == 0;
    }

    struct Commit {
      uuids::uuid uuid;
      nlohmann::json before;
      nlohmann::json after;
    };

    ImGuiContext* m_context = nullptr;
    std::string m_clipboard;
    std::shared_ptr<RingBufferSink> m_sink = std::make_shared<RingBufferSink>();
    fixtures::Scene m_scene;
    std::shared_ptr<ComponentEditor> m_editor = std::make_shared<ComponentEditor>();
    ObjectInspector m_inspector{ m_editor };
    std::vector<std::shared_ptr<Object>> m_shown;
    std::map<const Component*, ImVec2> m_headers;

    int m_edits = 0;
    int m_gesturesEnded = 0;
    std::vector<Commit> m_committed;
    std::vector<std::size_t> m_multiCommits;
  };
}

TEST_F(ComponentClipboardInspectorTest, CopyPutsTheRightClickedComponentOnTheClipboard)
{
  const auto source = addBody("Source", 7.0f);
  show({ source });

  rightClickHeader();
  chooseMenuItem(copyItem);

  const auto parsed = clipboardText::parse(m_clipboard, componentClipboard::clipboardKind);
  ASSERT_TRUE(parsed.content.has_value()) << parsed.error;
  EXPECT_EQ(*parsed.content, bodyOf(source)->serialize());
  EXPECT_FALSE(menuOpen());
  EXPECT_TRUE(nothingReported());
}

TEST_F(ComponentClipboardInspectorTest, PasteOnAnotherObjectIsOneCommittedEdit)
{
  const auto source = addBody("Source", 7.0f);
  const auto target = addBody("Target", 1.0f);
  show({ source });
  rightClickHeader();
  chooseMenuItem(copyItem);

  show({ target });
  const auto before = bodyOf(target)->serialize();
  pasteOntoShown();

  EXPECT_EQ(bodyOf(target)->serialize(), bodyOf(source)->serialize());
  ASSERT_EQ(m_committed.size(), 1u);
  EXPECT_EQ(m_committed.front().uuid, target->getUUID());
  EXPECT_EQ(m_committed.front().before, before);
  EXPECT_EQ(m_committed.front().after, bodyOf(source)->serialize());
  EXPECT_EQ(m_edits, 1);
  EXPECT_EQ(m_gesturesEnded, 1);
  EXPECT_TRUE(m_multiCommits.empty());
}

TEST_F(ComponentClipboardInspectorTest, PasteOnASelectionCommitsTheChangedObjectsOnce)
{
  const auto first = addBody("First", 1.0f);
  const auto already = addBody("Already", 7.0f);
  const auto third = addBody("Third", 3.0f);
  copyMass(7.0f);
  show({ first, already, third });

  pasteOntoShown();

  EXPECT_FLOAT_EQ(bodyOf(first)->getMass(), 7.0f);
  EXPECT_FLOAT_EQ(bodyOf(third)->getMass(), 7.0f);
  EXPECT_EQ(m_multiCommits, std::vector<std::size_t>{ 2 });
  EXPECT_TRUE(m_committed.empty());
  EXPECT_EQ(m_edits, 2);
  EXPECT_EQ(m_gesturesEnded, 1);
}

TEST_F(ComponentClipboardInspectorTest, PastingTheValuesItAlreadyHasCommitsNothing)
{
  const auto object = addBody("Same", 7.0f);
  copyMass(7.0f);
  show({ object });

  pasteOntoShown();

  EXPECT_TRUE(nothingReported());
  EXPECT_EQ(warnings(), 0);
}

TEST_F(ComponentClipboardInspectorTest, ARefusedClipboardChangesNothingAndLogs)
{
  const auto object = addBody("Target", 1.0f);
  show({ object });
  const auto before = bodyOf(object)->serialize();

  for (const std::string& text : { std::string{}, std::string("just some text"),
                                   clipboardText::write("component", { { "type", "Camera" } }).value() })
  {
    m_clipboard = text;
    const auto warningsBefore = warnings();

    pasteOntoShown();

    EXPECT_EQ(warnings(), warningsBefore + 1) << text;
    EXPECT_EQ(bodyOf(object)->serialize(), before) << text;
    EXPECT_TRUE(nothingReported()) << text;
  }
}

TEST_F(ComponentClipboardInspectorTest, AValueTheComponentRefusesLeavesItAsItWas)
{
  const auto object = addBody("Target", 1.0f);
  show({ object });
  auto content = bodyOf(object)->serialize();
  const auto before = content;
  // Friction is loaded before the value that throws, the mass after it.
  content["friction"] = 0.875;
  content["mass"] = 9.0;
  content["doGravity"] = "yes";
  m_clipboard = clipboardText::write("component", content).value();

  pasteOntoShown();

  EXPECT_EQ(bodyOf(object)->serialize(), before);
  EXPECT_EQ(warnings(), 1);
  EXPECT_TRUE(nothingReported());
}

TEST_F(ComponentClipboardInspectorTest, ANumberThatDoesNotFitRefusesTheWholePaste)
{
  const auto object = addBody("Target", 1.0f);
  show({ object });
  auto content = bodyOf(object)->serialize();
  const auto before = content;
  content["friction"] = 0.875;
  content["mass"] = 1e300;
  m_clipboard = clipboardText::write("component", content).value();

  pasteOntoShown();

  EXPECT_EQ(bodyOf(object)->serialize(), before);
  EXPECT_EQ(warnings(), 1);
  EXPECT_TRUE(nothingReported());
}

TEST_F(ComponentClipboardInspectorTest, ReadOnlyAllowsCopyButNotPaste)
{
  const auto object = addBody("Target", 4.0f);
  m_inspector.setEditable(false);
  show({ object });

  rightClickHeader();
  chooseMenuItem(copyItem);
  EXPECT_FALSE(m_clipboard.empty());

  copyMass(9.0f);
  pasteOntoShown();

  EXPECT_FLOAT_EQ(bodyOf(object)->getMass(), 4.0f);
  EXPECT_TRUE(nothingReported());
}

TEST_F(ComponentClipboardInspectorTest, PasteNeedsOnlyTheEditCallback)
{
  const auto object = addBody("Prefab", 1.0f);
  m_inspector.setEditCommittedCallback(nullptr);
  m_inspector.setMultiEditCommittedCallback(nullptr);
  m_inspector.setGestureEndedCallback(nullptr);
  copyMass(5.0f);
  show({ object });

  pasteOntoShown();

  EXPECT_FLOAT_EQ(bodyOf(object)->getMass(), 5.0f);
  EXPECT_EQ(m_edits, 1);
}

TEST_F(ComponentClipboardInspectorTest, TheMenuClosesWhenTheSelectionChangesUnderIt)
{
  const auto first = addBody("First", 1.0f);
  const auto second = addBody("Second", 2.0f);
  show({ first });
  rightClickHeader();
  ASSERT_TRUE(menuOpen());

  show({ second });

  EXPECT_FALSE(menuOpen());
}

TEST_F(ComponentClipboardInspectorTest, ARightClickOffTheHeaderOpensNothing)
{
  const auto object = addBody("Target", 1.0f);
  show({ object });
  const ImVec2 header = m_headers.at(bodyOf(object).get());

  click(ImVec2(header.x + 60.0f, header.y + 60.0f), ImGuiMouseButton_Right);
  EXPECT_FALSE(menuOpen());

  rightClickHeader();
  EXPECT_TRUE(menuOpen());
}
