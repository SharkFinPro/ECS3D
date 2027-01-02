#include <gtest/gtest.h>

#include "TestScene.h"
#include <MixedFields.h>
#include <components/AssetSlot.h>
#include <components/ScriptEditor.h>
#include <imgui.h>
#include <imgui_internal.h>
#include <nlohmann/json.hpp>
#include <objects/Object.h>

#include <cfloat>
#include <cstddef>
#include <string>
#include <vector>

namespace {
  // The kind of each asset slot drawn since the last clear.
  std::vector<std::string> drawnSlots;
}

// Stands in for AssetSlot.cpp, which needs the renderer.
bool drawAssetSlot(const std::shared_ptr<GpuAssetCache>&, const AssetRegistry*, const AssetSlotStyle& style,
                   const uuids::uuid&, uuids::uuid&, bool)
{
  drawnSlots.emplace_back(style.kind);
  ImGui::Button("slot", ImVec2(-FLT_MIN, 0.0f));

  return false;
}

namespace {
  using nlohmann::json;

  constexpr float inspectorWidth = 290.0f;
  // Long enough to be cut off by an indent, short enough to fit beside a top-level widget.
  const std::string label = "spawn delay";

  struct Kind {
    const char* name;
    json descriptor;
    json value;
  };

  std::vector<Kind> everyKind()
  {
    return {
      { "float", { { "type", "float" } }, 1.5 },
      { "ranged float", { { "type", "float" }, { "min", 0 }, { "max", 10 } }, 1.5 },
      { "int", { { "type", "int" } }, 2 },
      { "ranged int", { { "type", "int" }, { "min", 0 }, { "max", 10 } }, 2 },
      { "bool", { { "type", "bool" } }, true },
      { "string", { { "type", "string" } }, "text" },
      { "vector2", { { "type", "vector2" } }, { 1, 2 } },
      { "vector3", { { "type", "vector3" } }, { 1, 2, 3 } },
      { "color", { { "type", "vector3" }, { "color", true } }, { 1, 0, 0 } },
      { "enum", { { "type", "enum" }, { "options", { "A", "B" } } }, "A" },
      { "object", { { "type", "string" }, { "object", true } }, "" },
      { "asset", { { "type", "string" }, { "asset", "model" } }, "" },
      { "unknown", { { "type", "quaternion" } }, "x" },
    };
  }

  json named(json descriptor, const std::string& name)
  {
    descriptor["name"] = name;
    return descriptor;
  }

  json entry(json descriptor, const std::string& name, const json& value)
  {
    descriptor["name"] = name;
    descriptor["value"] = value;
    return descriptor;
  }

  // The kind as a field of its own, as a struct's member, as a list's element and as a member of an element.
  std::vector<json> everyPlace(const Kind& kind)
  {
    const json members = json::array({ named(kind.descriptor, label) });
    const json object = { { label, kind.value } };

    return {
      entry(kind.descriptor, label, kind.value),
      entry({ { "type", "struct" }, { "fields", members } }, "spawn", object),
      entry({ { "type", "list" }, { "element", kind.descriptor } }, "waves", json::array({ kind.value })),
      entry({ { "type", "list" }, { "element", { { "type", "struct" }, { "fields", members } } } }, "waves",
            json::array({ object })),
    };
  }

  struct Drawn {
    std::string text;
    float overflow = 0.0f;
  };

  class ScriptFieldWidgetsTest : public testing::Test {
  protected:
    void SetUp() override
    {
      m_context = ImGui::CreateContext();
      ImGuiIO& io = ImGui::GetIO();
      io.IniFilename = nullptr;
      io.LogFilename = nullptr;
      io.DisplaySize = ImVec2(800.0f, 2000.0f);
      io.DeltaTime = 1.0f / 60.0f;
      io.BackendFlags |= ImGuiBackendFlags_RendererHasTextures;
      drawnSlots.clear();
    }

    void TearDown() override
    {
      ImGui::DestroyContext(m_context);
    }

    // One frame of the field. Logging opens every tree node and collects the text drawn.
    Drawn draw(const json& field)
    {
      Drawn drawn;
      json fields = json::array({ field });

      ImGui::NewFrame();
      ImGui::SetNextWindowPos(ImVec2(0.0f, 0.0f));
      ImGui::SetNextWindowSize(ImVec2(inspectorWidth, 2000.0f));
      ImGui::Begin("Inspector");
      ImGui::LogToBuffer(8);

      drawScriptFieldWidgets(fields, MixedFields{}, nullptr, nullptr, nullptr);

      drawn.text = m_context->LogBuffer.c_str();
      ImGui::LogFinish();
      const ImGuiWindow* window = ImGui::GetCurrentWindow();
      drawn.overflow = window->DC.CursorMaxPos.x - window->WorkRect.Max.x;
      ImGui::End();
      ImGui::Render();

      return drawn;
    }

    // One frame of the fields in a wide window; returns where the first widget is.
    ImVec2 frame(json& fields, bool& edited, const MixedFields& mixed)
    {
      ImGui::NewFrame();
      ImGui::SetNextWindowPos(ImVec2(0.0f, 0.0f));
      ImGui::SetNextWindowSize(ImVec2(600.0f, 600.0f));
      ImGui::Begin("Typing");
      const ImVec2 start = ImGui::GetCursorScreenPos();
      edited = drawScriptFieldWidgets(fields, mixed, nullptr, nullptr, nullptr) || edited;
      ImGui::End();
      ImGui::Render();

      return { start.x + 5.0f, start.y + 5.0f };
    }

    // Clicks the first widget. Whether that reported an edit.
    bool click(json& fields, const MixedFields& mixed = {})
    {
      ImGuiIO& io = ImGui::GetIO();
      bool edited = false;
      const ImVec2 at = frame(fields, edited, mixed);
      io.AddMousePosEvent(at.x, at.y);
      frame(fields, edited, mixed);
      io.AddMouseButtonEvent(ImGuiMouseButton_Left, true);
      frame(fields, edited, mixed);
      io.AddMouseButtonEvent(ImGuiMouseButton_Left, false);
      frame(fields, edited, mixed);

      return edited;
    }

    ImGuiContext* m_context = nullptr;
  };

  TEST_F(ScriptFieldWidgetsTest, ResetReplacesThePartsThatAreNotFiniteAndKeepsTheRest)
  {
    struct Case {
      json field;
      json reset;
    };
    const std::vector<Case> cases = {
      { entry({ { "type", "float" } }, "speed", nullptr), 0.0 },
      { entry({ { "type", "float" }, { "min", 2 }, { "max", 10 } }, "speed", nullptr), 2.0 },
      { entry({ { "type", "float" }, { "min", -9 }, { "max", -3 } }, "speed", nullptr), -3.0 },
      { entry({ { "type", "vector2" } }, "cell", { nullptr, 4.0 }), { 0.0, 4.0 } },
      { entry({ { "type", "vector3" } }, "tint", { 1.0, nullptr, 2.0 }), { 1.0, 0.0, 2.0 } },
      { entry({ { "type", "vector3" }, { "color", true } }, "tint", { nullptr, 0.5, nullptr }), { 0.0, 0.5, 0.0 } },
    };

    for (const auto& [field, reset] : cases)
    {
      EXPECT_NE(draw(field).text.find("not finite"), std::string::npos) << field.dump();
      json fields = json::array({ field });

      EXPECT_TRUE(click(fields)) << field.dump();
      EXPECT_EQ(fields[0].at("value"), reset) << field.dump();
    }
  }

  TEST_F(ScriptFieldWidgetsTest, DraggingAnObjectOntoAReferenceSetsIt)
  {
    const auto scene = fixtures::makeScene();
    const std::string uuid = uuids::to_string(fixtures::addObject(scene, "Door")->getUUID());
    json fields = json::array({ entry({ { "type", "string" }, { "object", true } }, "button", "") });
    ImGuiIO& io = ImGui::GetIO();
    ImVec2 row;
    ImVec2 target;
    bool edited = false;

    // The row stands in for one of the Objects panel.
    const auto frame = [&] {
      ImGui::NewFrame();
      ImGui::SetNextWindowPos(ImVec2(0.0f, 0.0f));
      ImGui::SetNextWindowSize(ImVec2(600.0f, 600.0f));
      ImGui::Begin("Dragging");
      row = ImGui::GetCursorScreenPos();
      ImGui::Button("Door");
      if (ImGui::BeginDragDropSource())
      {
        ImGui::SetDragDropPayload("object", uuid.c_str(), uuid.size());
        ImGui::EndDragDropSource();
      }
      target = ImGui::GetCursorScreenPos();
      edited |= drawScriptFieldWidgets(fields, MixedFields{}, scene.objectManager.get(), nullptr, nullptr);
      ImGui::End();
      ImGui::Render();
    };

    frame();
    io.AddMousePosEvent(row.x + 5.0f, row.y + 5.0f);
    frame();
    io.AddMouseButtonEvent(ImGuiMouseButton_Left, true);
    frame();
    io.AddMousePosEvent(target.x + 5.0f, target.y + 5.0f);
    frame();
    frame();
    EXPECT_FALSE(edited);
    io.AddMouseButtonEvent(ImGuiMouseButton_Left, false);
    frame();
    frame();

    EXPECT_TRUE(edited);
    EXPECT_EQ(fields[0].at("value"), uuid);
  }

  TEST_F(ScriptFieldWidgetsTest, DrawsEveryKindInEveryPlaceWithinANarrowInspector)
  {
    for (const auto& kind : everyKind())
    {
      const auto places = everyPlace(kind);
      for (std::size_t place = 0; place < places.size(); ++place)
      {
        SCOPED_TRACE(std::string(kind.name) + " in place " + std::to_string(place));
        const std::string expected = place == 2 ? "[0]" : label;
        drawnSlots.clear();

        const auto drawn = draw(places[place]);

        if (std::string(kind.name) == "asset")
        {
          EXPECT_EQ(drawnSlots, std::vector<std::string>{ expected });
        }
        else
        {
          EXPECT_NE(drawn.text.find(expected), std::string::npos) << drawn.text;
        }
        EXPECT_LE(drawn.overflow, 0.0f);
      }
    }
  }
}
