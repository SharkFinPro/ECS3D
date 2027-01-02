#include <gtest/gtest.h>

#include <MixedFields.h>
#include <components/AssetSlot.h>
#include <components/ScriptEditor.h>
#include <imgui.h>
#include <imgui_internal.h>
#include <nlohmann/json.hpp>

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

  // The kind as a field of its own and as a struct's member.
  std::vector<json> everyPlace(const Kind& kind)
  {
    const json members = json::array({ named(kind.descriptor, label) });
    const json object = { { label, kind.value } };

    return {
      entry(kind.descriptor, label, kind.value),
      entry({ { "type", "struct" }, { "fields", members } }, "spawn", object),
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
    ImVec2 frame(json& fields, bool& edited)
    {
      ImGui::NewFrame();
      ImGui::SetNextWindowPos(ImVec2(0.0f, 0.0f));
      ImGui::SetNextWindowSize(ImVec2(600.0f, 600.0f));
      ImGui::Begin("Typing");
      const ImVec2 start = ImGui::GetCursorScreenPos();
      edited = drawScriptFieldWidgets(fields, MixedFields{}, nullptr, nullptr, nullptr) || edited;
      ImGui::End();
      ImGui::Render();

      return { start.x + 5.0f, start.y + 5.0f };
    }

    // Ctrl+Clicks the first widget, types the text and presses the key. Whether that reported an edit.
    bool type(json& fields, const char* text, const ImGuiKey key)
    {
      ImGuiIO& io = ImGui::GetIO();
      bool edited = false;
      const ImVec2 at = frame(fields, edited);
      io.AddMousePosEvent(at.x, at.y);
      frame(fields, edited);
      io.AddKeyEvent(ImGuiMod_Ctrl, true);
      io.AddMouseButtonEvent(ImGuiMouseButton_Left, true);
      frame(fields, edited);
      io.AddMouseButtonEvent(ImGuiMouseButton_Left, false);
      io.AddKeyEvent(ImGuiMod_Ctrl, false);
      frame(fields, edited);
      io.AddInputCharactersUTF8(text);
      frame(fields, edited);
      io.AddKeyEvent(key, true);
      frame(fields, edited);
      io.AddKeyEvent(key, false);
      frame(fields, edited);

      return edited;
    }

    ImGuiContext* m_context = nullptr;
  };

  TEST_F(ScriptFieldWidgetsTest, TypingZeroOverANumberThatIsNotFiniteIsAnEdit)
  {
    for (const json descriptor : { json{ { "type", "float" } },
                                   json{ { "type", "float" }, { "min", 0 }, { "max", 10 } } })
    {
      json fields = json::array({ entry(descriptor, "speed", nullptr) });

      EXPECT_TRUE(type(fields, "0", ImGuiKey_Enter)) << descriptor.dump();
      EXPECT_EQ(fields[0].at("value"), 0.0) << descriptor.dump();

      fields[0]["value"] = nullptr;
      EXPECT_FALSE(type(fields, "0", ImGuiKey_Escape)) << descriptor.dump();
      EXPECT_TRUE(fields[0].at("value").is_null()) << descriptor.dump();
    }
  }

  TEST_F(ScriptFieldWidgetsTest, EditingOnePartOfAVectorLeavesTheOnesThatAreNotFinite)
  {
    const std::vector<json> cases = {
      entry({ { "type", "vector2" } }, "cell", { 1, nullptr }),
      entry({ { "type", "vector3" } }, "tint", { 1, nullptr, 2 }),
      entry({ { "type", "vector3" }, { "color", true } }, "tint", { 1, nullptr, 2 }),
    };

    for (const auto& field : cases)
    {
      json fields = json::array({ field });

      EXPECT_TRUE(type(fields, "7", ImGuiKey_Enter)) << field.dump();

      json expected = field.at("value");
      expected[0] = 7.0;
      EXPECT_EQ(fields[0].at("value"), expected) << field.dump();
      EXPECT_NE(draw(fields[0]).text.find("not finite"), std::string::npos) << field.dump();
    }
  }

  TEST_F(ScriptFieldWidgetsTest, DrawsEveryKindInEveryPlaceWithinANarrowInspector)
  {
    for (const auto& kind : everyKind())
    {
      const auto places = everyPlace(kind);
      for (std::size_t place = 0; place < places.size(); ++place)
      {
        SCOPED_TRACE(std::string(kind.name) + " in place " + std::to_string(place));
        drawnSlots.clear();

        const auto drawn = draw(places[place]);

        if (std::string(kind.name) == "asset")
        {
          EXPECT_EQ(drawnSlots, std::vector<std::string>{ label });
        }
        else
        {
          EXPECT_NE(drawn.text.find(label), std::string::npos) << drawn.text;
        }
        EXPECT_LE(drawn.overflow, 0.0f);
      }
    }
  }

  TEST_F(ScriptFieldWidgetsTest, ShowsANumberThatIsNotFiniteAsSuch)
  {
    for (const auto& kind : everyKind())
    {
      if (kind.descriptor.at("type") != "float")
      {
        continue;
      }

      for (const auto& field : everyPlace({ kind.name, kind.descriptor, nullptr }))
      {
        const auto drawn = draw(field);
        EXPECT_NE(drawn.text.find("not finite"), std::string::npos) << drawn.text;
      }

      const auto finite = draw(entry(kind.descriptor, label, 1.5));
      EXPECT_EQ(finite.text.find("not finite"), std::string::npos) << finite.text;
    }
  }
}
