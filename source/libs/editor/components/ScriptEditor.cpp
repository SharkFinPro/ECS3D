#include "ScriptEditor.h"
#include "../ComponentEditor.h"
#include "../AssetDisplay.h"
#include "../AssetDragDrop.h"
#include "../EditorTheme.h"
#include "../GuiComponents.h"
#include "../MixedFields.h"
#include "../ObjectChoices.h"
#include "AssetSlot.h"
#include "ScriptFieldAsset.h"
#include "ScriptFieldColor.h"
#include "ScriptFieldDescription.h"
#include "ScriptFieldLabel.h"
#include "ScriptFieldSlider.h"
#include "ScriptFieldString.h"
#include <ScriptObjectReferences.h>
#include <objects/Object.h>
#include <objects/components/Script.h>
#include <nlohmann/json.hpp>
#include <uuid.h>
#include <imgui.h>
#include <cstddef>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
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
    const bool fieldMixed = row.isMixed();
    ImGui::PushItemFlag(ImGuiItemFlags_MixedValue, fieldMixed);
    const bool changed = range
      ? drawScriptFieldSlider(row.label.c_str(), value, *range, fieldMixed)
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
    const bool fieldMixed = row.isMixed();
    ImGui::PushItemFlag(ImGuiItemFlags_MixedValue, fieldMixed);
    const bool changed = range
      ? drawScriptFieldSlider(row.label.c_str(), value, *range, fieldMixed)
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

  bool drawVector2Field(const FieldRow& row)
  {
    const auto& value = row.field.at("value");
    // Null stands for a number JSON cannot hold.
    const auto component = [&value](const std::size_t i)
    {
      return value.is_array() && value.size() == 2 && value.at(i).is_number() ? value.at(i).get<float>() : 0.0f;
    };
    float vec[2] = { component(0), component(1) };
    const float previous[2] = { vec[0], vec[1] };
    ImGui::PushItemFlag(ImGuiItemFlags_MixedValue, row.isMixed());
    const bool changed = ImGui::DragFloat2(row.label.c_str(), vec, 0.1f);
    ImGui::PopItemFlag();
    if (changed && gc::acceptFinite(row.name.c_str(), &vec[0], previous[0])
        && gc::acceptFinite(row.name.c_str(), &vec[1], previous[1]))
    {
      row.field["value"] = { vec[0], vec[1] };
      return row.edited();
    }

    return false;
  }

  bool drawEnumField(const FieldRow& row)
  {
    const auto& value = row.field.at("value");
    const std::string current = value.is_string() ? value.get<std::string>() : std::string();
    const bool fieldMixed = row.isMixed();
    ImGui::PushItemFlag(ImGuiItemFlags_MixedValue, fieldMixed);
    const bool open = ImGui::BeginCombo(row.label.c_str(), current.c_str());
    ImGui::PopItemFlag();
    if (!open)
    {
      return false;
    }

    bool edited = false;
    for (const auto& option : scriptFieldOptions(row.field))
    {
      const bool picked = ImGui::Selectable(option.c_str(), option == current && !fieldMixed);
      const bool chosen = picked && row.mixed.picked(row.key, option != current);
      if (chosen)
      {
        row.field["value"] = option;
      }
      edited |= chosen;
    }

    ImGui::EndCombo();
    return edited;
  }

  // The open combo's rows; holds the value of the one picked this frame.
  std::optional<std::string> pickObject(const ObjectManager* manager, const std::string& current,
                                        const bool fieldMixed)
  {
    const auto selected = current.empty() ? std::optional(uuids::uuid{}) : uuids::uuid::from_string(current);
    std::optional<std::string> chosen;

    for (const auto& choice : objectChoices::buildChoices(manager, {}, objectChoices::noneLabel))
    {
      ImGui::PushID(uuids::to_string(choice.uuid).c_str());
      if (ImGui::Selectable(choice.label.c_str(), selected == choice.uuid && !fieldMixed))
      {
        chosen = objectChoices::referenceValue(choice.uuid);
      }
      ImGui::PopID();
    }

    return chosen;
  }

  // An Objects row dragged onto the item just drawn.
  std::optional<std::string> acceptObjectDrop(const ObjectManager* manager)
  {
    if (!ImGui::BeginDragDropTarget())
    {
      return std::nullopt;
    }

    std::optional<std::string> dropped;
    if (const ImGuiPayload* payload = ImGui::AcceptDragDropPayload("object"))
    {
      dropped = objectChoices::droppedReference(
        manager, std::string_view(static_cast<const char*>(payload->Data), payload->DataSize));
    }
    ImGui::EndDragDropTarget();

    return dropped;
  }

  bool drawObjectField(const FieldRow& row, const ObjectManager* manager)
  {
    const auto& value = row.field.at("value");
    const std::string current = value.is_string() ? value.get<std::string>() : std::string();
    const bool fieldMixed = row.isMixed();
    std::optional<std::string> chosen;

    ImGui::PushItemFlag(ImGuiItemFlags_MixedValue, fieldMixed);
    const bool open = ImGui::BeginCombo(row.label.c_str(),
                                        objectChoices::referenceLabel(manager, current).c_str());
    ImGui::PopItemFlag();
    if (open)
    {
      chosen = pickObject(manager, current, fieldMixed);
      ImGui::EndCombo();
    }

    if (ImGui::BeginPopupContextItem("objectMenu"))
    {
      if (ImGui::MenuItem("Clear", nullptr, false, fieldMixed || !current.empty()))
      {
        chosen = "";
      }
      ImGui::EndPopup();
    }

    if (auto dropped = acceptObjectDrop(manager))
    {
      chosen = std::move(dropped);
    }

    const bool edited = chosen && row.mixed.picked(row.key, *chosen != current);
    if (edited)
    {
      row.field["value"] = *chosen;
    }

    return edited;
  }

  bool drawFieldValue(const FieldRow& row, const ObjectManager* manager, const AssetRegistry* registry,
                      const std::shared_ptr<GpuAssetCache>& cache)
  {
    // Only a string field can be an asset reference, so this goes ahead of the widget for its type.
    if (const auto assetType = scriptFieldAssetType(row.field))
    {
      return drawAssetField(row, *assetType, registry, cache);
    }

    if (isScriptObjectReference(row.field))
    {
      return drawObjectField(row, manager);
    }

    static constexpr std::pair<const char*, bool(*)(const FieldRow&)> widgets[] = {
      { "float", drawFloatField }, { "int", drawIntField }, { "bool", drawBoolField },
      { "string", drawStringField }, { "vector2", drawVector2Field }, { "vector3", drawVector3Field },
      { "enum", drawEnumField }
    };

    const std::string type = row.field.at("type");
    if (type == "struct")
    {
      ImGui::BeginDisabled();
      ImGui::LabelText(row.label.c_str(), "(not editable)");
      ImGui::EndDisabled();
      return false;
    }

    for (const auto& [widgetType, draw] : widgets)
    {
      if (type == widgetType)
      {
        return draw(row);
      }
    }

    const auto& value = row.field.at("value");
    ImGui::LabelText(row.label.c_str(), "%s", value.is_string() ? value.get<std::string>().c_str() : "");
    return false;
  }
}

bool drawScriptFieldWidgets(nlohmann::json& fields, const MixedFields& mixed, const ObjectManager* manager,
                            const AssetRegistry* registry, const std::shared_ptr<GpuAssetCache>& cache)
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

    edited = drawFieldValue(row, manager, registry, cache) || edited;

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
      const Object* owner = script->getOwner();
      edited = drawScriptFieldWidgets(fields, mixed, owner ? owner->getManager() : nullptr, registry, cache);

      if (edited)
      {
        script->setFields(fields);
      }
    }

    return edited;
  });
}
