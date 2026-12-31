#include "ScriptEditor.h"
#include "../ComponentEditor.h"
#include "../AssetDisplay.h"
#include "../AssetDragDrop.h"
#include "../EditorTheme.h"
#include "../GuiComponents.h"
#include "../MixedFields.h"
#include "AssetSlot.h"
#include "ScriptFieldAsset.h"
#include "ScriptFieldColor.h"
#include "ScriptFieldLabel.h"
#include "ScriptFieldString.h"
#include <objects/components/Script.h>
#include <nlohmann/json.hpp>
#include <uuid.h>
#include <imgui.h>
#include <memory>
#include <string>
#include <utility>

bool drawScriptFieldWidgets(nlohmann::json& fields, const MixedFields& mixed, const AssetRegistry* registry,
                            const std::shared_ptr<GpuAssetCache>& cache)
{
  bool edited = false;

  for (auto& field : fields)
  {
    if (!field.contains("name") || !field.contains("type") || !field.contains("value"))
    {
      continue;
    }

    const std::string name = field.at("name");
    const std::string type = field.at("type");
    const std::string label = scriptFieldLabel(field) + "##" + name;
    // mixedTopLevelKeys reports a disagreeing script field as "fields.<name>" rather than the whole
    // "fields" array, so only this one entry's widget shows a mixed state.
    const bool fieldMixed = mixed.contains("fields." + name);

    ImGui::PushID(name.c_str());

    if (type == "float")
    {
      float value = field.at("value");
      const float previous = value;
      ImGui::PushItemFlag(ImGuiItemFlags_MixedValue, fieldMixed);
      const bool changed = ImGui::DragFloat(label.c_str(), &value, 0.1f);
      ImGui::PopItemFlag();
      if (changed && gc::acceptFinite(name.c_str(), &value, previous))
      {
        field["value"] = value;
        edited = mixed.edited("fields." + name);
      }
    }
    else if (type == "int")
    {
      int value = field.at("value");
      ImGui::PushItemFlag(ImGuiItemFlags_MixedValue, fieldMixed);
      const bool changed = ImGui::DragInt(label.c_str(), &value);
      ImGui::PopItemFlag();
      if (changed)
      {
        field["value"] = value;
        edited = mixed.edited("fields." + name);
      }
    }
    else if (type == "bool")
    {
      bool value = field.at("value");
      ImGui::PushItemFlag(ImGuiItemFlags_MixedValue, fieldMixed);
      const bool changed = ImGui::Checkbox(label.c_str(), &value);
      ImGui::PopItemFlag();
      if (changed)
      {
        // ImGui's MixedValue only changes the rendering (the dash) - a click still flips whichever
        // value the primary object happened to hold, which can land on false. A click on a mixed
        // checkbox resolves the whole selection to true, matching accentCheckbox's own rule.
        field["value"] = fieldMixed ? true : value;
        edited = mixed.edited("fields." + name);
      }
    }
    else if (const auto assetType = scriptFieldAssetType(field))
    {
      const std::string kind = scriptFieldLabel(field);
      const AssetSlotStyle slot{ "assetSlot", kind.c_str(), assetDragDrop::payloadId(*assetType),
                                 assetDisplay::hasThumbnail(*assetType), assetDisplay::icon(*assetType),
                                 assetDisplay::color(*assetType) };
      uuids::uuid dropped;

      if (drawAssetSlot(cache, registry, slot, scriptFieldUUID(field.at("value")), dropped, fieldMixed))
      {
        field["value"] = uuids::to_string(dropped);
        edited = mixed.edited("fields." + name);
      }

      if (ImGui::BeginPopupContextItem("assetSlotMenu"))
      {
        const bool empty = field.at("value").is_string() && field.at("value").get<std::string>().empty();
        if (ImGui::MenuItem("Clear", nullptr, false, fieldMixed || !empty))
        {
          field["value"] = "";
          edited = mixed.edited("fields." + name);
        }

        ImGui::EndPopup();
      }
    }
    else if (type == "string")
    {
      std::string text;
      const auto change = drawScriptFieldString(label.c_str(), field.at("value"), fieldMixed, text);
      if (change != ScriptStringEdit::none)
      {
        field["value"] = std::move(text);
        const std::string key = "fields." + name;
        edited = change == ScriptStringEdit::reverted ? mixed.reverted(key) : mixed.edited(key);
      }
    }
    else if (type == "vector3")
    {
      const auto& value = field.at("value");
      float vec[3] = {
        value.is_array() && value.size() == 3 ? value.at(0).get<float>() : 0.0f,
        value.is_array() && value.size() == 3 ? value.at(1).get<float>() : 0.0f,
        value.is_array() && value.size() == 3 ? value.at(2).get<float>() : 0.0f
      };
      const float previous[3] = { vec[0], vec[1], vec[2] };
      ImGui::PushItemFlag(ImGuiItemFlags_MixedValue, fieldMixed);
      const bool changed = scriptFieldIsColor(field)
        ? ImGui::ColorEdit3(label.c_str(), vec)
        : ImGui::DragFloat3(label.c_str(), vec, 0.1f);
      ImGui::PopItemFlag();
      if (changed)
      {
        if (gc::acceptFinite3(name.c_str(), vec, previous))
        {
          field["value"] = { vec[0], vec[1], vec[2] };
          edited = mixed.edited("fields." + name);
        }
      }
    }
    else
    {
      ImGui::LabelText(label.c_str(), "%s", field.at("value").is_string()
        ? std::string(field.at("value")).c_str() : "");
    }

    ImGui::PopID();
  }

  return edited;
}

void drawScriptFaultLine(const std::string& line)
{
  if (line.empty())
  {
    return;
  }

  ImGui::PushStyleColor(ImGuiCol_Text, theme::danger);
  ImGui::TextWrapped("%s", line.c_str());
  ImGui::PopStyleColor();
}

void registerScriptEditor(ComponentEditor& componentEditor, const AssetRegistry* registry,
                          const std::shared_ptr<GpuAssetCache>& cache,
                          const ScriptErrorLine& errorLineFor)
{
  componentEditor.registerHandler("Script",
    [registry, cache, errorLineFor](const std::shared_ptr<Component>& component, const MixedFields& mixed) -> bool {
    const auto script = std::dynamic_pointer_cast<Script>(component);
    if (!script)
    {
      return false;
    }

    bool edited = false;

    const bool open = ComponentEditor::displayHeader(component, "Script (" + script->getClassName() + ")");

    // Under the header, so a collapsed script still says it is stopped.
    drawScriptFaultLine(errorLineFor ? errorLineFor(*component, mixed) : std::string());

    if (open)
    {
      // The exposed-field blob is synced from the live C# instance on the server. Edit a copy and push
      // it back; the editor sends it on as a component edit, the server writes it into the instance.
      nlohmann::json fields = script->getFields();
      edited = drawScriptFieldWidgets(fields, mixed, registry, cache);

      if (edited)
      {
        script->setFields(fields);
      }
    }

    return edited;
  });
}
