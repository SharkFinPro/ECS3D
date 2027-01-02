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
#include "ScriptFieldDescription.h"
#include "ScriptFieldLabel.h"
#include "ScriptFieldString.h"
#include <objects/components/Script.h>
#include <nlohmann/json.hpp>
#include <uuid.h>
#include <imgui.h>
#include <memory>
#include <string>
#include <utility>

namespace {
  // One entry of the field array, and what its widget needs to know about it.
  struct FieldRow {
    nlohmann::json& field;
    const MixedFields& mixed;
    std::string name;
    std::string label;
    // mixedTopLevelKeys reports a disagreeing script field as "fields.<name>" rather than the whole
    // "fields" array, so only this one entry's widget shows a mixed state.
    std::string key;

    [[nodiscard]] bool isMixed() const { return mixed.contains(key); }

    [[nodiscard]] bool edited() const { return mixed.edited(key); }
  };

  bool drawFloatField(const FieldRow& row)
  {
    float value = row.field.at("value");
    const float previous = value;
    const auto range = scriptFieldRange<float>(row.field);
    ImGui::PushItemFlag(ImGuiItemFlags_MixedValue, row.isMixed());
    const bool changed = range
      ? ImGui::SliderFloat(row.label.c_str(), &value, range->first, range->second, "%.3f",
                           ImGuiSliderFlags_AlwaysClamp)
      : ImGui::DragFloat(row.label.c_str(), &value, 0.1f);
    ImGui::PopItemFlag();
    if (changed && gc::acceptFinite(row.name.c_str(), &value, previous))
    {
      row.field["value"] = value;
      return row.edited();
    }

    return false;
  }

  bool drawIntField(const FieldRow& row)
  {
    int value = row.field.at("value");
    const auto range = scriptFieldRange<int>(row.field);
    ImGui::PushItemFlag(ImGuiItemFlags_MixedValue, row.isMixed());
    const bool changed = range
      ? ImGui::SliderInt(row.label.c_str(), &value, range->first, range->second, "%d", ImGuiSliderFlags_AlwaysClamp)
      : ImGui::DragInt(row.label.c_str(), &value);
    ImGui::PopItemFlag();
    if (changed)
    {
      row.field["value"] = value;
      return row.edited();
    }

    return false;
  }

  bool drawBoolField(const FieldRow& row)
  {
    bool value = row.field.at("value");
    const bool fieldMixed = row.isMixed();
    ImGui::PushItemFlag(ImGuiItemFlags_MixedValue, fieldMixed);
    const bool changed = ImGui::Checkbox(row.label.c_str(), &value);
    ImGui::PopItemFlag();
    if (changed)
    {
      // ImGui's MixedValue only changes the rendering (the dash) - a click still flips whichever
      // value the primary object happened to hold, which can land on false. A click on a mixed
      // checkbox resolves the whole selection to true, matching accentCheckbox's own rule.
      row.field["value"] = fieldMixed ? true : value;
      return row.edited();
    }

    return false;
  }

  bool drawAssetField(const FieldRow& row, const AssetType assetType, const AssetRegistry* registry,
                      const std::shared_ptr<GpuAssetCache>& cache)
  {
    const std::string kind = scriptFieldLabel(row.field);
    const AssetSlotStyle slot{ "assetSlot", kind.c_str(), assetDragDrop::payloadId(assetType),
                               assetDisplay::hasThumbnail(assetType), assetDisplay::icon(assetType),
                               assetDisplay::color(assetType) };
    const bool fieldMixed = row.isMixed();
    uuids::uuid dropped;
    bool edited = false;

    if (drawAssetSlot(cache, registry, slot, scriptFieldUUID(row.field.at("value")), dropped, fieldMixed))
    {
      row.field["value"] = uuids::to_string(dropped);
      edited = row.edited();
    }

    if (ImGui::BeginPopupContextItem("assetSlotMenu"))
    {
      const auto& value = row.field.at("value");
      const bool empty = value.is_string() && value.get<std::string>().empty();
      if (ImGui::MenuItem("Clear", nullptr, false, fieldMixed || !empty))
      {
        row.field["value"] = "";
        edited = row.edited();
      }

      ImGui::EndPopup();
    }

    return edited;
  }

  bool drawStringField(const FieldRow& row)
  {
    std::string text;
    const auto change = drawScriptFieldString(row.label.c_str(), row.field.at("value"), row.isMixed(), text);
    if (change == ScriptStringEdit::none)
    {
      return false;
    }

    row.field["value"] = std::move(text);
    return change == ScriptStringEdit::reverted ? row.mixed.reverted(row.key) : row.edited();
  }

  bool drawVector3Field(const FieldRow& row)
  {
    const auto& value = row.field.at("value");
    const bool valid = value.is_array() && value.size() == 3;
    float vec[3] = {
      valid ? value.at(0).get<float>() : 0.0f,
      valid ? value.at(1).get<float>() : 0.0f,
      valid ? value.at(2).get<float>() : 0.0f
    };
    const float previous[3] = { vec[0], vec[1], vec[2] };
    ImGui::PushItemFlag(ImGuiItemFlags_MixedValue, row.isMixed());
    const bool changed = scriptFieldIsColor(row.field)
      ? ImGui::ColorEdit3(row.label.c_str(), vec)
      : ImGui::DragFloat3(row.label.c_str(), vec, 0.1f);
    ImGui::PopItemFlag();
    if (changed && gc::acceptFinite3(row.name.c_str(), vec, previous))
    {
      row.field["value"] = { vec[0], vec[1], vec[2] };
      return row.edited();
    }

    return false;
  }

  bool drawFieldValue(const FieldRow& row, const AssetRegistry* registry, const std::shared_ptr<GpuAssetCache>& cache)
  {
    const std::string type = row.field.at("type");
    if (type == "float")
    {
      return drawFloatField(row);
    }

    if (type == "int")
    {
      return drawIntField(row);
    }

    if (type == "bool")
    {
      return drawBoolField(row);
    }

    if (const auto assetType = scriptFieldAssetType(row.field))
    {
      return drawAssetField(row, *assetType, registry, cache);
    }

    if (type == "string")
    {
      return drawStringField(row);
    }

    if (type == "vector3")
    {
      return drawVector3Field(row);
    }

    const auto& value = row.field.at("value");
    ImGui::LabelText(row.label.c_str(), "%s", value.is_string() ? value.get<std::string>().c_str() : "");
    return false;
  }
}

bool drawScriptFieldWidgets(nlohmann::json& fields, const MixedFields& mixed, const AssetRegistry* registry,
                            const std::shared_ptr<GpuAssetCache>& cache)
{
  bool edited = false;

  for (auto& field : fields)
  {
    if (!field.contains("name") || !field.contains("type") || !field.contains("value") || scriptFieldIsHidden(field))
    {
      continue;
    }

    const std::string name = field.at("name");
    const FieldRow row{ field, mixed, name, scriptFieldLabel(field) + "##" + name, "fields." + name };

    ImGui::PushID(name.c_str());

    if (const auto header = scriptFieldText(field, "header"); !header.empty())
    {
      ImGui::SeparatorText(header.c_str());
    }

    edited = drawFieldValue(row, registry, cache) || edited;

    if (const auto tooltip = scriptFieldText(field, "tooltip"); !tooltip.empty() && ImGui::IsItemHovered())
    {
      ImGui::SetTooltip("%s", tooltip.c_str());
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
