#ifndef PREVIEWRENDERGATE_H
#define PREVIEWRENDERGATE_H

#include <uuid.h>
#include <cstddef>
#include <cstdint>
#include <optional>

// Everything that changes what an on request preview shows and that the renderer does not notice by itself.
struct PreviewLook {
  uuids::uuid model;
  // The loaded mesh, and the asset resets so far: a reload changes what a uuid draws.
  const void* mesh = nullptr;
  std::uint64_t resetCount = 0;
  float yawDegrees = 0.0f;
  float pitchDegrees = 0.0f;
  float distance = 0.0f;
  float width = 0.0f;
  float height = 0.0f;
  int lightingDetail = 0;
  bool rayTracing = false;
  // What decides the level of detail drawn: the renderer's setting, and what the mesh has made and holds.
  float lodPixelError = 0.0f;
  std::uint32_t lodFinestLevel = 0;
  std::uint32_t meshLodCount = 0;
  std::uint32_t meshFinestResidentLevel = 0;
  // The clip a rig is shown in, where in it, and the registry version the clip was read at. Zero without one.
  uuids::uuid clip;
  float clipPhase = 0.0f;
  std::size_t registryVersion = 0;

  bool operator==(const PreviewLook&) const = default;
};

// Decides which frames an on request preview renders, so an idle one renders none.
class PreviewRenderGate {
public:
  // Frames asked for after a change, which covers what takes the renderer more than one.
  static constexpr std::uint32_t settleFrames = 3;

  // Called once a frame the preview is shown; returns the frames to request from its view. streaming is whether the
  // mesh is still changing its levels of detail, whose arrival is a change too.
  [[nodiscard]] std::uint32_t frames(const PreviewLook& look, const bool streaming)
  {
    const bool changed = m_look != look || m_streaming || streaming;
    m_look = look;
    m_streaming = streaming;

    return changed ? settleFrames : 0;
  }

  // For a view made anew, which has shown nothing yet.
  void forget()
  {
    m_look.reset();
    m_streaming = false;
  }

private:
  std::optional<PreviewLook> m_look;
  bool m_streaming = false;
};

#endif //PREVIEWRENDERGATE_H
