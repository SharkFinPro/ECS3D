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
#include "ScriptFieldList.h"
#include "ScriptFieldRows.h"
#include "ScriptFieldSlider.h"
#include "ScriptFieldString.h"
#include <ScriptObjectReferences.h>
#include <objects/Object.h>
#include <objects/components/Script.h>
#include <nlohmann/json.hpp>
#include <uuid.h>
#include <imgui.h>
#include <algorithm>
#include <cstddef>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>

namespace {
  // One value to draw: a field entry's, or one inside a list or struct.
  struct FieldRow {
    // What the value is: a field entry, or a list's element or a struct's member.
    const nlohmann::json& descriptor;
    nlohmann::json& value;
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
    float value = row.value.get<float>();
    const float previous = value;
    const auto range = scriptFieldRange<float>(row.descriptor);
    const bool fieldMixed = row.isMixed();
    ImGui::PushItemFlag(ImGuiItemFlags_MixedValue, fieldMixed);
    const bool changed = range
      ? drawScriptFieldSlider(row.label.c_str(), value, *range, fieldMixed)
      : ImGui::DragFloat(row.label.c_str(), &value, 0.1f);
    ImGui::PopItemFlag();
    if (changed && gc::acceptFinite(row.name.c_str(), &value, previous))
    {
      row.value = value;
      return row.edited();
    }

    return false;
  }

  bool drawIntField(const FieldRow& row)
  {
    int value = row.value.get<int>();
    const auto range = scriptFieldRange<int>(row.descriptor);
    const bool fieldMixed = row.isMixed();
    ImGui::PushItemFlag(ImGuiItemFlags_MixedValue, fieldMixed);
    const bool changed = range
      ? drawScriptFieldSlider(row.label.c_str(), value, *range, fieldMixed)
      : ImGui::DragInt(row.label.c_str(), &value);
    ImGui::PopItemFlag();
    if (changed)
    {
      row.value = value;
      return row.edited();
    }

    return false;
  }

  bool drawBoolField(const FieldRow& row)
  {
    bool value = row.value.get<bool>();
    const bool fieldMixed = row.isMixed();
    ImGui::PushItemFlag(ImGuiItemFlags_MixedValue, fieldMixed);
    const bool changed = ImGui::Checkbox(row.label.c_str(), &value);
    ImGui::PopItemFlag();
    if (changed)
    {
      // ImGui's MixedValue only changes the rendering (the dash) - a click still flips whichever
      // value the primary object happened to hold, which can land on false. A click on a mixed
      // checkbox resolves the whole selection to true, matching accentCheckbox's own rule.
      row.value = fieldMixed ? true : value;
      return row.edited();
    }

    return false;
  }

  bool drawAssetField(const FieldRow& row, const AssetType assetType, const AssetRegistry* registry,
                      const std::shared_ptr<GpuAssetCache>& cache)
  {
    // A list element has no name of its own, so this is the label it is drawn with.
    const std::string kind = row.label.substr(0, row.label.find("##"));
    const AssetSlotStyle slot{ "assetSlot", kind.c_str(), assetDragDrop::payloadId(assetType),
                               assetDisplay::hasThumbnail(assetType), assetDisplay::icon(assetType),
                               assetDisplay::color(assetType) };
    const bool fieldMixed = row.isMixed();
    uuids::uuid dropped;
    bool edited = false;

    if (drawAssetSlot(cache, registry, slot, scriptFieldUUID(row.value), dropped, fieldMixed))
    {
      row.value = uuids::to_string(dropped);
      edited = row.edited();
    }

    if (ImGui::BeginPopupContextItem("assetSlotMenu"))
    {
      const auto& value = row.value;
      const bool empty = value.is_string() && value.get<std::string>().empty();
      if (ImGui::MenuItem("Clear", nullptr, false, fieldMixed || !empty))
      {
        row.value = "";
        edited = row.edited();
      }

      ImGui::EndPopup();
    }

    return edited;
  }

  bool drawStringField(const FieldRow& row)
  {
    std::string text;
    const auto change = drawScriptFieldString(row.label.c_str(), row.value, row.isMixed(), text);
    if (change == ScriptStringEdit::none)
    {
      return false;
    }

    row.value = std::move(text);
    return change == ScriptStringEdit::reverted ? row.mixed.reverted(row.key) : row.edited();
  }

  bool drawVector3Field(const FieldRow& row)
  {
    const auto& value = row.value;
    const bool valid = value.is_array() && value.size() == 3;
    float vec[3] = {
      valid ? value.at(0).get<float>() : 0.0f,
      valid ? value.at(1).get<float>() : 0.0f,
      valid ? value.at(2).get<float>() : 0.0f
    };
    const float previous[3] = { vec[0], vec[1], vec[2] };
    ImGui::PushItemFlag(ImGuiItemFlags_MixedValue, row.isMixed());
    const bool changed = scriptFieldIsColor(row.descriptor)
      ? ImGui::ColorEdit3(row.label.c_str(), vec)
      : ImGui::DragFloat3(row.label.c_str(), vec, 0.1f);
    ImGui::PopItemFlag();
    if (changed && gc::acceptFinite3(row.name.c_str(), vec, previous))
    {
      row.value = { vec[0], vec[1], vec[2] };
      return row.edited();
    }

    return false;
  }

  bool drawVector2Field(const FieldRow& row)
  {
    const auto& value = row.value;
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
      row.value = { vec[0], vec[1] };
      return row.edited();
    }

    return false;
  }

  bool drawEnumField(const FieldRow& row)
  {
    const auto& value = row.value;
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
    for (const auto& option : scriptFieldOptions(row.descriptor))
    {
      const bool picked = ImGui::Selectable(option.c_str(), option == current && !fieldMixed);
      const bool chosen = picked && row.mixed.picked(row.key, option != current);
      if (chosen)
      {
        row.value = option;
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
    const auto& value = row.value;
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
      row.value = *chosen;
    }

    return edited;
  }

  // The objects and assets the widgets choose from.
  struct FieldSources {
    const ObjectManager* manager;
    const AssetRegistry* registry;
    const std::shared_ptr<GpuAssetCache>& cache;
    // Where the top-level widgets start.
    float left;
  };

  bool drawEntry(const FieldRow& row, const FieldSources& sources);

  bool drawWidget(const FieldRow& row, const FieldSources& sources)
  {
    // Only a string field can be an asset reference, so this goes ahead of the widget for its type.
    if (const auto assetType = scriptFieldAssetType(row.descriptor))
    {
      return drawAssetField(row, *assetType, sources.registry, sources.cache);
    }

    if (isScriptObjectReference(row.descriptor))
    {
      return drawObjectField(row, sources.manager);
    }

    static constexpr std::pair<const char*, bool(*)(const FieldRow&)> widgets[] = {
      { "float", drawFloatField }, { "int", drawIntField }, { "bool", drawBoolField },
      { "string", drawStringField }, { "vector2", drawVector2Field }, { "vector3", drawVector3Field },
      { "enum", drawEnumField }
    };

    const std::string type = row.descriptor.at("type");
    if (scriptValueIsNonFinite(type, row.value))
    {
      return drawScriptNotFinite(row.label, row.descriptor, row.value, row.isMixed()) && row.edited();
    }

    for (const auto& [widgetType, draw] : widgets)
    {
      if (type == widgetType)
      {
        return draw(row);
      }
    }

    const auto& value = row.value;
    ImGui::LabelText(row.label.c_str(), "%s", value.is_string() ? value.get<std::string>().c_str() : "");
    return false;
  }

  bool drawFieldValue(const FieldRow& row, const FieldSources& sources)
  {
    // The label follows the widget, so a nested widget gives up its indent to keep the label in view.
    const float indent = ImGui::GetCursorPosX() - sources.left;
    ImGui::PushItemWidth(std::max(ImGui::CalcItemWidth() - indent, 1.0f));
    const bool edited = drawWidget(row, sources);
    ImGui::PopItemWidth();

    return edited;
  }

  void drawFieldTooltip(const nlohmann::json& descriptor)
  {
    if (const auto tooltip = scriptFieldText(descriptor, "tooltip"); !tooltip.empty() && ImGui::IsItemHovered())
    {
      ImGui::SetTooltip("%s", tooltip.c_str());
    }
  }

  bool drawMembers(const FieldRow& row, const FieldSources& sources)
  {
    return drawScriptMembers(row.descriptor.at("fields"), [&](const nlohmann::json& member, const std::string& name) {
      if (!row.value.contains(name))
      {
        row.value[name] = scriptFieldDefault(member);
      }

      // A member's edit is an edit of the whole field, so it keeps the field's key.
      const FieldRow inner{ member, row.value[name], row.mixed, name, scriptFieldLabel(member) + "##" + name,
                            row.key };

      return drawEntry(inner, sources);
    });
  }

  bool drawStruct(const FieldRow& row, const FieldSources& sources)
  {
    const bool open = ImGui::TreeNode(row.label.c_str());
    drawFieldTooltip(row.descriptor);
    if (!open)
    {
      return false;
    }

    const bool edited = row.value.is_object() && drawMembers(row, sources);
    ImGui::TreePop();

    return edited;
  }

  bool drawElement(const FieldRow& row, const FieldSources& sources, const std::size_t index,
                   std::optional<ScriptListAction>& action)
  {
    const auto& element = row.descriptor.at("element");
    const std::string name = "[" + std::to_string(index) + "]";
    const FieldRow inner{ element, row.value[index], row.mixed, row.name, name, row.key };
    bool edited = false;

    ImGui::PushID(static_cast<int>(index));

    if (scriptFieldText(element, "type") == "struct")
    {
      const bool open = ImGui::TreeNode(name.c_str());
      drawScriptElementButtons(index, row.value.size(), action);
      if (open)
      {
        edited = inner.value.is_object() && drawMembers(inner, sources);
        ImGui::TreePop();
      }
    }
    else
    {
      edited = drawFieldValue(inner, sources);
      drawScriptElementButtons(index, row.value.size(), action);
    }

    ImGui::PopID();

    return edited;
  }

  bool drawList(const FieldRow& row, const FieldSources& sources)
  {
    const std::size_t count = row.value.is_array() ? row.value.size() : 0;
    // The id stays put while the count in the label changes.
    const std::string label = scriptFieldLabel(row.descriptor) + " (" + std::to_string(count) + ")###" + row.name;
    const bool open = ImGui::TreeNode(label.c_str());
    drawFieldTooltip(row.descriptor);
    if (!open)
    {
      return false;
    }

    bool edited = false;
    std::optional<ScriptListAction> action;
    for (std::size_t i = 0; i < count; ++i)
    {
      edited = drawElement(row, sources, i, action) || edited;
    }

    ImGui::BeginDisabled(count >= maxScriptListElements);
    if (ImGui::SmallButton("Add"))
    {
      action = ScriptListAction{ ScriptListAction::Kind::add };
    }
    ImGui::EndDisabled();

    if (action && applyScriptListAction(row.value, row.descriptor.at("element"), *action))
    {
      edited = row.edited();
    }

    ImGui::TreePop();

    return edited;
  }

  bool drawEntry(const FieldRow& row, const FieldSources& sources)
  {
    if (const auto header = scriptFieldText(row.descriptor, "header"); !header.empty())
    {
      ImGui::SeparatorText(header.c_str());
    }

    const auto type = scriptFieldText(row.descriptor, "type");
    const bool composite = type == "list" || type == "struct";

    if (composite && row.isMixed())
    {
      ImGui::LabelText(row.label.c_str(), "(multiple values)");
      drawFieldTooltip(row.descriptor);
      return false;
    }

    if (composite)
    {
      return type == "list" ? drawList(row, sources) : drawStruct(row, sources);
    }

    const bool edited = drawFieldValue(row, sources);
    drawFieldTooltip(row.descriptor);

    return edited;
  }
}

bool drawScriptFieldWidgets(nlohmann::json& fields, const MixedFields& mixed, const ObjectManager* manager,
                            const AssetRegistry* registry, const std::shared_ptr<GpuAssetCache>& cache)
{
  bool edited = false;
  const FieldSources sources{ manager, registry, cache, ImGui::GetCursorPosX() };

  for (auto& field : fields)
  {
    if (!field.contains("name") || !field.contains("type") || !field.contains("value") || scriptFieldIsHidden(field))
    {
      continue;
    }

    const std::string name = field.at("name");
    const FieldRow row{ field, field["value"], mixed, name, scriptFieldLabel(field) + "##" + name,
                        "fields." + name };

    ImGui::PushID(name.c_str());
    edited = drawEntry(row, sources) || edited;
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
