#include "ParticleEffectInspector.h"
#include "AssetDragDrop.h"
#include "GuiComponents.h"
#include "components/AssetSlot.h"
#include <assets/AssetRegistry.h>
#include <imgui.h>
#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <initializer_list>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace {
  bool dragFloat(const char* label, float& value, const float lo, const float hi, const float speed = 0.05f)
  {
    if (!gc::labeledDrag(label, &value, speed))
    {
      return false;
    }

    value = std::clamp(value, lo, hi);

    return true;
  }

  bool dragCount(const char* label, uint32_t& value, const uint32_t lo, const uint32_t hi)
  {
    gc::rowLabel(label);

    int shown = static_cast<int>(value);
    ImGui::PushID(label);
    ImGui::SetNextItemWidth(ImGui::GetContentRegionAvail().x);
    const bool edited = ImGui::DragInt("##v", &shown, std::max(1.0f, static_cast<float>(hi) / 400.0f));
    ImGui::PopID();

    if (edited)
    {
      value = static_cast<uint32_t>(std::clamp<int64_t>(shown, lo, hi));
    }

    return edited;
  }

  // Two rows that keep min <= max, the order the file format enforces on load.
  bool dragRange(const char* label, ParticleRange& range, const float lo, const float hi, const float speed = 0.05f)
  {
    bool edited = false;

    if (dragFloat((std::string(label) + " Min").c_str(), range.min, lo, hi, speed))
    {
      range.max = std::max(range.max, range.min);
      edited = true;
    }

    if (dragFloat((std::string(label) + " Max").c_str(), range.max, lo, hi, speed))
    {
      range.min = std::min(range.min, range.max);
      edited = true;
    }

    return edited;
  }

  bool dragVec3(const char* label, glm::vec3& value, const float lo, const float hi, const float speed = 0.05f)
  {
    const glm::vec3 previous = value;

    // xyzGui's axis ids are fixed, so two rows in one section need their own scope.
    ImGui::PushID(label);
    const bool edited = gc::xyzGui(label, &value.x, &value.y, &value.z, speed);
    ImGui::PopID();

    if (!edited)
    {
      return false;
    }

    if (!std::isfinite(value.x) || !std::isfinite(value.y) || !std::isfinite(value.z))
    {
      value = previous;
      return false;
    }

    value = glm::clamp(value, glm::vec3(lo), glm::vec3(hi));

    return true;
  }

  // The names follow the enumerators' order.
  template <typename E>
  bool enumCombo(const char* label, E& value, const std::initializer_list<const char*> names)
  {
    gc::rowLabel(label);

    const int current = static_cast<int>(value);
    bool edited = false;

    ImGui::PushID(label);
    ImGui::SetNextItemWidth(ImGui::GetContentRegionAvail().x);
    if (ImGui::BeginCombo("##c", *(names.begin() + current)))
    {
      int index = 0;
      for (const char* name : names)
      {
        if (ImGui::Selectable(name, index == current))
        {
          value = static_cast<E>(index);
          edited = true;
        }

        ++index;
      }

      ImGui::EndCombo();
    }
    ImGui::PopID();

    return edited;
  }

  bool section(const char* label)
  {
    return gc::sectionHeader(label, false, nullptr);
  }
}

ParticleEffectInspector::ParticleEffectInspector(std::shared_ptr<GpuAssetCache> assetCache)
  : m_assetCache(std::move(assetCache))
{}

void ParticleEffectInspector::setPreviewCallback(ParticleEffectEdits::PreviewCallback callback)
{
  m_edits.setPreviewCallback(std::move(callback));
}

void ParticleEffectInspector::setCommitCallback(ParticleEffectEdits::CommitCallback callback)
{
  m_edits.setCommitCallback(std::move(callback));
}

void ParticleEffectInspector::setAssetRegistry(const AssetRegistry* registry)
{
  m_assetRegistry = registry;
}

void ParticleEffectInspector::setEditable(const bool editable)
{
  m_editable = editable;
}

bool ParticleEffectInspector::hasPendingEdit() const
{
  return m_edits.hasPendingChange();
}

void ParticleEffectInspector::settle()
{
  m_edits.settle();
}

void ParticleEffectInspector::display(const AssetRecord& record)
{
  const bool rebuilt = m_edits.select(record.uuid, record.path, record.body);

  ImGui::Spacing();
  gc::sectionLabel("Layers");
  ImGui::Spacing();

  if (!m_edits.effect())
  {
    gc::dashedBox("Particle effect body unavailable");
    return;
  }

  displayLayerList();

  // The layer count catches a removal that leaves the next layer at the selected index.
  const size_t layerCount = m_edits.effect()->layers.size();
  if (rebuilt || record.uuid != m_overLifeAsset || m_edits.selectedLayerIndex() != m_overLifeLayer ||
      layerCount != m_overLifeLayerCount)
  {
    m_colorGradient.clearSelection();
    m_sizeCurve.clearSelection();
    m_speedCurve.clearSelection();
    m_overLifeAsset = record.uuid;
    m_overLifeLayer = m_edits.selectedLayerIndex();
    m_overLifeLayerCount = layerCount;
  }

  ImGui::Spacing();

  ImGui::BeginDisabled(!m_editable);
  if (auto* layer = m_edits.selectedLayer(); layer && displayLayer(*layer))
  {
    m_edits.edited();
  }
  ImGui::EndDisabled();

  m_edits.endFrame(ImGui::IsAnyItemActive());
}

void ParticleEffectInspector::displayLayerList()
{
  const auto& layers = m_edits.effect()->layers;

  for (size_t i = 0; i < layers.size(); ++i)
  {
    ImGui::PushID(static_cast<int>(i));
    if (ImGui::Selectable(layers[i].name.c_str(), i == m_edits.selectedLayerIndex()))
    {
      m_edits.selectLayer(i);
    }
    ImGui::PopID();
  }

  const size_t selected = m_edits.selectedLayerIndex();

  ImGui::Spacing();
  ImGui::BeginDisabled(!m_editable);

  ImGui::BeginDisabled(layers.size() >= ParticleEffect::maxLayers);
  if (ImGui::Button("Add"))
  {
    m_edits.addLayer();
  }
  ImGui::EndDisabled();

  ImGui::SameLine();
  ImGui::BeginDisabled(layers.size() <= 1);
  if (ImGui::Button("Remove"))
  {
    m_edits.removeLayer(selected);
  }
  ImGui::EndDisabled();

  ImGui::SameLine();
  ImGui::BeginDisabled(selected == 0);
  if (ImGui::Button("Up"))
  {
    m_edits.moveLayer(selected, -1);
  }
  ImGui::EndDisabled();

  ImGui::SameLine();
  ImGui::BeginDisabled(selected + 1 >= layers.size());
  if (ImGui::Button("Down"))
  {
    m_edits.moveLayer(selected, 1);
  }
  ImGui::EndDisabled();

  // The buffer follows the layer except while the field is being typed in.
  if (!m_nameFieldActive)
  {
    std::strncpy(m_nameBuffer, m_edits.effect()->layers[m_edits.selectedLayerIndex()].name.c_str(),
                 sizeof(m_nameBuffer) - 1);
  }

  gc::rowLabel("Name");
  ImGui::SetNextItemWidth(ImGui::GetContentRegionAvail().x);
  ImGui::InputText("##layerName", m_nameBuffer, sizeof(m_nameBuffer));

  // The list above may have changed the selection while the field was still being typed in.
  const bool active = ImGui::IsItemActive();
  if (active && !m_nameFieldActive)
  {
    m_nameLayer = m_edits.selectedLayerIndex();
  }

  m_nameFieldActive = active;

  if (ImGui::IsItemDeactivatedAfterEdit())
  {
    m_edits.renameLayer(m_nameLayer, m_nameBuffer);
  }

  ImGui::EndDisabled();
}

bool ParticleEffectInspector::displayLayer(ParticleLayer& layer)
{
  bool edited = false;

  ImGui::PushID("particleLayerSections");
  edited |= displayEmission(layer);
  edited |= displayShape(layer);
  edited |= displayParticles(layer);
  edited |= displayOverLife(layer);
  edited |= displayForces(layer);
  edited |= displayRendering(layer);
  ImGui::PopID();

  return edited;
}

bool ParticleEffectInspector::displayEmission(ParticleLayer& layer)
{
  bool edited = false;

  if (!section("Emission"))
  {
    return false;
  }

  edited |= dragCount("Max Particles", layer.maxParticles, 1, ParticleEffect::maxParticlesPerLayer);

  if (dragFloat("Duration", layer.duration, ParticleLayer::minDuration, ParticleLayer::maxDuration))
  {
    for (auto& burst : layer.bursts)
    {
      burst.time = std::min(burst.time, layer.duration);
    }

    edited = true;
  }

  edited |= gc::accentCheckbox("Looping", &layer.looping);
  edited |= gc::accentCheckbox("Prewarm", &layer.prewarm);
  edited |= dragFloat("Rate", layer.rate, 0.0f, ParticleLayer::maxRate, 0.5f);

  std::optional<size_t> removed;
  for (size_t i = 0; i < layer.bursts.size(); ++i)
  {
    auto& burst = layer.bursts[i];

    ImGui::PushID(static_cast<int>(i));
    ImGui::TextDisabled("Burst %zu", i + 1);
    edited |= dragFloat("Time", burst.time, 0.0f, layer.duration);
    edited |= dragCount("Count", burst.count, 1, ParticleLayer::maxBurstCount);
    if (ImGui::Button("Remove Burst"))
    {
      removed = i;
    }
    ImGui::PopID();
  }

  if (removed)
  {
    layer.bursts.erase(layer.bursts.begin() + static_cast<std::ptrdiff_t>(*removed));
    edited = true;
  }

  ImGui::BeginDisabled(layer.bursts.size() >= ParticleEffect::maxBursts);
  if (ImGui::Button("Add Burst"))
  {
    layer.bursts.emplace_back();
    edited = true;
  }
  ImGui::EndDisabled();

  return edited;
}

bool ParticleEffectInspector::displayShape(ParticleLayer& layer)
{
  bool edited = false;

  if (!section("Shape"))
  {
    return false;
  }

  edited |= enumCombo("Shape", layer.shape, { "Point", "Sphere", "Cone", "Box" });
  edited |= dragFloat("Radius", layer.radius, 0.0f, ParticleLayer::maxRadius);
  edited |= dragFloat("Angle", layer.angle, 0.0f, ParticleLayer::maxAngle, 0.5f);
  edited |= dragVec3("Box Extents", layer.boxExtents, 0.0f, ParticleLayer::maxExtent);
  edited |= gc::accentCheckbox("Emit From Surface", &layer.emitFromSurface);
  edited |= gc::accentCheckbox("Random Direction", &layer.randomDirection);

  return edited;
}

bool ParticleEffectInspector::displayParticles(ParticleLayer& layer)
{
  bool edited = false;

  if (!section("Particles"))
  {
    return false;
  }

  edited |= dragRange("Lifetime", layer.lifetime, ParticleLayer::minLifetime, ParticleLayer::maxLifetime);
  edited |= dragRange("Speed", layer.speed, -ParticleLayer::maxSpeed, ParticleLayer::maxSpeed);
  edited |= dragRange("Size", layer.size, 0.0f, ParticleLayer::maxSize, 0.01f);
  edited |= dragRange("Rotation", layer.rotation, -ParticleLayer::maxRotation, ParticleLayer::maxRotation, 0.5f);
  edited |= dragRange("Spin", layer.angularVelocity, -ParticleLayer::maxAngularVelocity,
                      ParticleLayer::maxAngularVelocity, 0.5f);

  return edited;
}

bool ParticleEffectInspector::displayOverLife(ParticleLayer& layer)
{
  bool edited = false;

  if (!section("Over Life"))
  {
    return false;
  }

  edited |= m_colorGradient.display("Color", layer.colorOverLife);
  edited |= m_sizeCurve.display("Size", layer.sizeOverLife);
  edited |= m_speedCurve.display("Speed", layer.speedOverLife);

  return edited;
}

bool ParticleEffectInspector::displayForces(ParticleLayer& layer)
{
  bool edited = false;

  if (!section("Forces"))
  {
    return false;
  }

  edited |= dragFloat("Gravity", layer.gravity, -ParticleLayer::maxForce, ParticleLayer::maxForce);
  edited |= dragFloat("Drag", layer.drag, 0.0f, ParticleLayer::maxDrag);
  edited |= dragVec3("Force", layer.constantForce, -ParticleLayer::maxForce, ParticleLayer::maxForce);
  edited |= dragFloat("Noise", layer.noiseStrength, 0.0f, ParticleLayer::maxNoiseStrength);
  edited |= dragFloat("Noise Freq", layer.noiseFrequency, ParticleLayer::minNoiseFrequency,
                      ParticleLayer::maxNoiseFrequency, 0.01f);

  return edited;
}

bool ParticleEffectInspector::displayRendering(ParticleLayer& layer)
{
  bool edited = false;

  if (!section("Rendering"))
  {
    return false;
  }

  uuids::uuid dropped;
  const AssetSlotStyle slot{ "particleTextureSlot", "Texture", assetDragDrop::texture, true,
                             gc::SecIcon::image, theme::accent };
  if (drawAssetSlot(m_assetCache, m_assetRegistry, slot, layer.texture.value_or(uuids::uuid{}), dropped))
  {
    layer.texture = dropped;
    edited = true;
  }

  ImGui::BeginDisabled(!layer.texture);
  if (ImGui::Button("Clear Texture"))
  {
    layer.texture.reset();
    edited = true;
  }
  ImGui::EndDisabled();

  edited |= dragCount("Flip Columns", layer.flipbookColumns, 1, ParticleLayer::maxFlipbookCells);
  edited |= dragCount("Flip Rows", layer.flipbookRows, 1, ParticleLayer::maxFlipbookCells);
  edited |= dragFloat("Flip FPS", layer.flipbookFps, 0.0f, ParticleLayer::maxFlipbookFps, 0.5f);
  edited |= enumCombo("Blend", layer.blend, { "Alpha", "Additive" });
  edited |= enumCombo("Facing", layer.facing, { "Camera", "Velocity", "Horizontal" });
  edited |= enumCombo("Space", layer.space, { "World", "Local" });

  return edited;
}
