#include "RagdollInspector.h"
#include "GuiComponents.h"
#include <assets/AssetRegistry.h>
#include <imgui.h>
#include <algorithm>
#include <array>
#include <cstddef>
#include <utility>

namespace {
  // In the enumerators' order.
  constexpr std::array<const char*, 3> shapeNames{"Capsule", "Box", "Sphere"};
  constexpr std::array<const char*, 3> jointNames{"Ball", "Hinge", "Fixed"};

  constexpr float lengthSpeed = 0.005f;
  constexpr std::size_t shownRows = 8;

  template <typename Kind>
  bool kindCombo(const char* label, Kind& kind, const std::array<const char*, 3>& names)
  {
    gc::rowLabel(label);
    ImGui::PushID(label);
    ImGui::SetNextItemWidth(ImGui::GetContentRegionAvail().x);

    int index = static_cast<int>(kind);
    const bool edited = ImGui::Combo("##kind", &index, names.data(), static_cast<int>(names.size()));
    kind = static_cast<Kind>(index);

    ImGui::PopID();

    return edited;
  }

  bool vectorRow(const char* label, glm::vec3& value, const float speed)
  {
    return gc::xyzGuiBoxed(label, &value.x, &value.y, &value.z, speed);
  }

  void textRow(const char* label, const char* value)
  {
    gc::rowLabel(label);
    ImGui::TextUnformatted(value);
  }

  void displayMissingBones(const std::vector<RagdollRow>& rows, const RagdollDefinition& definition)
  {
    for (const auto& row : rows)
    {
      if (row.bone < 0)
      {
        const std::string warning = "The skeleton has no bone '" + definition.bodies[row.body].bone +
                                    "', so its body is ignored.";
        gc::textWrappedColored(theme::danger, warning.c_str());
      }
    }
  }
}

void RagdollInspector::setCommitCallback(RagdollEdits::CommitCallback callback)
{
  m_edits.setCommitCallback(std::move(callback));
}

void RagdollInspector::setAssetRegistry(const AssetRegistry* registry)
{
  m_assetRegistry = registry;
}

void RagdollInspector::setEditable(const bool editable)
{
  m_editable = editable;
}

void RagdollInspector::settle()
{
  m_edits.settle();
}

bool RagdollInspector::hasPendingEdit() const
{
  return m_edits.hasPendingChange();
}

void RagdollInspector::display(const AssetRecord& record)
{
  m_edits.select(record.uuid, record.path, record.body);

  ImGui::Spacing();

  const auto asset = m_assetRegistry ? m_assetRegistry->ragdoll(record.uuid) : nullptr;
  const auto skeleton = asset ? m_assetRegistry->skeleton(asset->skeleton) : nullptr;
  const RagdollDefinition* definition = m_edits.definition();
  if (!definition || !skeleton)
  {
    // Nothing below draws the widgets that would end a pending edit.
    m_edits.settle();
    gc::textWrappedColored(theme::t2, "This ragdoll's data could not be read.");
    return;
  }

  const auto rows = ragdollRows(*definition, skeleton->skeleton);

  float total = 0.0f;
  for (const auto& body : definition->bodies)
  {
    total += body.mass;
  }
  ImGui::TextWrapped("%zu bodies, total mass %.2f", definition->bodies.size(), static_cast<double>(total));

  displayMissingBones(rows, *definition);
  displayBodyList(rows);

  const RagdollBody* selected = m_edits.selectedBody();
  const auto row = std::ranges::find_if(rows, [&](const RagdollRow& candidate) {
    return &definition->bodies[candidate.body] == selected;
  });

  ImGui::BeginDisabled(!m_editable);

  if (row != rows.end())
  {
    displaySelectedBody(*row);
  }

  // Last, as adding or removing a body leaves the rows above out of date.
  displayActions(skeleton->skeleton);

  ImGui::EndDisabled();

  m_edits.endFrame(ImGui::IsAnyItemActive());
}

void RagdollInspector::displayBodyList(const std::vector<RagdollRow>& rows)
{
  // The header and a few rows, so that the selected body's fields stay on screen.
  const float rowHeight = ImGui::GetTextLineHeight() + 2.0f * ImGui::GetStyle().CellPadding.y;
  const float height = rowHeight * static_cast<float>(std::min(rows.size(), shownRows) + 1) + 2.0f;
  constexpr ImGuiTableFlags flags = ImGuiTableFlags_RowBg | ImGuiTableFlags_BordersOuter | ImGuiTableFlags_ScrollY;
  if (!ImGui::BeginTable("##ragdollBodies", 3, flags, ImVec2(0.0f, height)))
  {
    return;
  }

  // Bone takes what the other two, as wide as their text, leave over.
  ImGui::TableSetupScrollFreeze(0, 1);
  ImGui::TableSetupColumn("Bone", ImGuiTableColumnFlags_WidthStretch);
  ImGui::TableSetupColumn("Shape", ImGuiTableColumnFlags_WidthFixed);
  ImGui::TableSetupColumn("Mass", ImGuiTableColumnFlags_WidthFixed);
  ImGui::TableHeadersRow();

  for (const auto& row : rows)
  {
    const RagdollBody& body = m_edits.definition()->bodies[row.body];

    ImGui::TableNextRow();
    ImGui::TableNextColumn();
    ImGui::PushID(static_cast<int>(row.body));
    if (ImGui::Selectable("##body", &body == m_edits.selectedBody(), ImGuiSelectableFlags_SpanAllColumns))
    {
      m_edits.selectBone(body.bone);
    }
    ImGui::PopID();
    if (ImGui::IsItemHovered())
    {
      ImGui::SetTooltip("%s", body.bone.c_str());
    }
    if (m_scrollToSelected && &body == m_edits.selectedBody())
    {
      ImGui::SetScrollHereY();
      m_scrollToSelected = false;
    }

    ImGui::SameLine(0.0f, 0.0f);
    ImGui::TextColored(row.bone < 0 ? theme::danger : theme::t1, "%s", body.bone.c_str());
    ImGui::TableNextColumn();
    ImGui::TextUnformatted(shapeNames[static_cast<std::size_t>(body.shape.kind)]);
    ImGui::TableNextColumn();
    ImGui::Text("%.2f", static_cast<double>(body.mass));
  }

  ImGui::EndTable();
}

void RagdollInspector::displaySelectedBody(const RagdollRow& row)
{
  RagdollBody body = *m_edits.shownBody();
  bool edited = false;

  ImGui::Spacing();
  gc::sectionLabel("Body");
  textRow("Bone", body.bone.c_str());

  const char* none = row.bone < 0 ? "Not in the skeleton" : "None (free)";
  textRow("Body above", row.above.empty() ? none : row.above.c_str());

  displayShape(body.shape, edited);
  edited |= gc::labeledDrag("Mass", &body.mass, 0.05f);

  // A joint holds a body to the one above, so a free body has none to set.
  if (!row.above.empty())
  {
    displayJoint(body.joint, edited);
  }

  if (edited)
  {
    m_edits.editBody(body);
  }
}

void RagdollInspector::displayShape(RagdollShape& shape, bool& edited)
{
  edited |= kindCombo("Shape", shape.kind, shapeNames);

  if (shape.kind == RagdollShapeKind::Box)
  {
    edited |= vectorRow("Half extents", shape.halfExtents, lengthSpeed);
  }
  else
  {
    edited |= gc::labeledDrag("Radius", &shape.radius, lengthSpeed);
  }

  if (shape.kind == RagdollShapeKind::Capsule)
  {
    edited |= gc::labeledDrag("Height", &shape.height, lengthSpeed);
  }

  edited |= vectorRow("Center", shape.center, lengthSpeed);

  glm::vec3 degrees = m_rotation.degrees(shape.rotation);
  if (vectorRow("Rotation", degrees, 0.5f))
  {
    shape.rotation = m_rotation.turnedTo(degrees);
    edited = true;
  }
}

void RagdollInspector::displayJoint(RagdollJoint& joint, bool& edited)
{
  ImGui::Spacing();
  gc::sectionLabel("Joint");

  edited |= kindCombo("Kind", joint.kind, jointNames);
  edited |= vectorRow("Axis", joint.axis, 0.01f);

  if (joint.kind != RagdollJointKind::Fixed)
  {
    edited |= gc::labeledDrag("Lower limit", &joint.lowerLimit, 0.5f);
    edited |= gc::labeledDrag("Upper limit", &joint.upperLimit, 0.5f);
  }

  if (joint.kind == RagdollJointKind::Ball)
  {
    edited |= gc::labeledDrag("Swing limit", &joint.swingLimit, 0.5f);
  }

  edited |= gc::labeledDrag("Damping", &joint.damping, 0.05f);
}

void RagdollInspector::displayActions(const Skeleton& skeleton)
{
  ImGui::Spacing();

  ImGui::BeginDisabled(m_edits.definition()->bodies.size() <= 1);
  if (gc::accentButton("Remove", gc::SecIcon::minus, 30.0f))
  {
    // A copy: removing the body destroys the name it holds.
    const std::string bone = m_edits.selectedBody()->bone;
    m_edits.removeBody(bone);
  }
  ImGui::EndDisabled();

  displayAddBone(skeleton);

  if (gc::accentButton("Reset to starter", gc::SecIcon::none, 30.0f))
  {
    m_edits.reset(skeleton);
  }
}

void RagdollInspector::displayAddBone(const Skeleton& skeleton)
{
  const auto bones = bonesWithoutBody(*m_edits.definition(), skeleton);

  gc::rowLabel("Add bone");
  ImGui::SetNextItemWidth(ImGui::GetContentRegionAvail().x);

  ImGui::BeginDisabled(bones.empty());
  if (ImGui::BeginCombo("##addBone", bones.empty() ? "Every bone has a body" : "Choose a bone"))
  {
    for (std::size_t i = 0; i < bones.size(); ++i)
    {
      ImGui::PushID(static_cast<int>(i));
      if (ImGui::Selectable(bones[i].c_str()))
      {
        m_scrollToSelected = m_edits.addBody(skeleton, bones[i]);
      }
      ImGui::PopID();
    }

    ImGui::EndCombo();
  }
  ImGui::EndDisabled();
}
