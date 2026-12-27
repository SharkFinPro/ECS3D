#ifndef SCENEPREVIEWCONTROL_H
#define SCENEPREVIEWCONTROL_H

#include <ScenePreviewWire.h>
#include <assets/AssetRegistry.h>
#include <algorithm>
#include <cmath>
#include <optional>
#include <string>
#include <uuid.h>

// Whether the compiled scene script of this class overrides preview.
[[nodiscard]] inline bool hasScenePreview(const AssetRegistry& registry, const std::string& className)
{
  for (const auto& entry : registry.getAssets())
  {
    const auto& record = entry.second;

    if (record.type == AssetType::Script && record.className == className && record.hasPreview)
    {
      return true;
    }
  }

  return false;
}

// The editor's one scene script preview: what it asks of the server and what to do with the answers. It sends and
// draws nothing itself; the caller sends the returned request and applies the overlay change. Session only.
class ScenePreviewControl
{
public:
  enum class Overlay {
    keep,
    replace, // with the changes of the answer just handled
    clear
  };

  struct Outcome {
    std::optional<ScenePreviewRequest> request;
    Overlay overlay = Overlay::keep;
  };

  // What the editor knows this frame. previewable is about the active preview's class: it is on the current scene and
  // still has a preview.
  struct Facts {
    std::optional<uuids::uuid> currentScene;
    bool stopped = false;
    bool previewable = false;
    bool editable = false; // connected to a server that takes edits
  };

  // No time is sent, so the server follows the script's previewStart.
  [[nodiscard]] Outcome turnOn(const uuids::uuid& scene, const std::string& className)
  {
    if (isOn(scene, className) || scene.is_nil() || className.empty() ||
        className.size() > replication::maxPreviewClassNameBytes)
    {
      return {};
    }

    m_active = Active{ .scene = scene, .className = className };

    return { .request = request(true), .overlay = Overlay::clear };
  }

  [[nodiscard]] Outcome setTime(const float time)
  {
    if (!m_active || !std::isfinite(time))
    {
      return {};
    }

    m_active->time = std::clamp(time, 0.0f, 1.0f);
    m_active->userTime = true;

    return { .request = request(true) };
  }

  [[nodiscard]] Outcome turnOff()
  {
    if (!m_active)
    {
      return {};
    }

    Outcome outcome{ .request = request(false), .overlay = Overlay::clear };
    m_active.reset();

    return outcome;
  }

  [[nodiscard]] Outcome handle(const ScenePreviewAnswer& answer)
  {
    const bool forActive = isOn(answer.scene, answer.className);

    if (answer.result == ScenePreviewResult::shown)
    {
      return handleShown(answer, forActive);
    }

    if (!forActive)
    {
      return {};
    }

    if (answer.result == ScenePreviewResult::ended)
    {
      // A request in flight across the end can restart the preview on the server, so it is told to stop too.
      return turnOff();
    }

    m_active->failed = true;

    return { .overlay = Overlay::clear };
  }

  [[nodiscard]] Outcome update(const Facts& facts)
  {
    if (!m_active)
    {
      return {};
    }

    if (!facts.editable)
    {
      m_active.reset();
      return { .overlay = Overlay::clear };
    }

    if (!facts.stopped || facts.currentScene != m_active->scene || !facts.previewable)
    {
      return turnOff();
    }

    return {};
  }

  // Forgets the preview without telling the server, for a new connection or project.
  void reset()
  {
    m_active.reset();
  }

  [[nodiscard]] bool active() const
  {
    return m_active.has_value();
  }

  [[nodiscard]] bool isOn(const uuids::uuid& scene, const std::string& className) const
  {
    return m_active && m_active->scene == scene && m_active->className == className;
  }

  // Empty while off.
  [[nodiscard]] std::string className() const
  {
    return m_active ? m_active->className : std::string();
  }

  // What the slider shows: the user's value once they set one, else the last answer's.
  [[nodiscard]] float time() const
  {
    return m_active ? m_active->time : 0.0f;
  }

  [[nodiscard]] bool failed() const
  {
    return m_active && m_active->failed;
  }

private:
  struct Active {
    uuids::uuid scene;
    std::string className;
    float time = 0.0f;
    bool userTime = false;
    bool failed = false;
  };

  [[nodiscard]] ScenePreviewRequest request(const bool on) const
  {
    return { .scene = m_active->scene,
             .className = m_active->className,
             .on = on,
             .time = on && m_active->userTime ? std::optional(m_active->time) : std::nullopt };
  }

  [[nodiscard]] Outcome handleShown(const ScenePreviewAnswer& answer, const bool forActive)
  {
    if (forActive)
    {
      m_active->failed = false;

      if (!m_active->userTime)
      {
        m_active->time = answer.time;
      }

      return { .overlay = Overlay::replace };
    }

    if (m_active)
    {
      return {};
    }

    return { .request = ScenePreviewRequest{ .scene = answer.scene, .className = answer.className, .on = false } };
  }

  std::optional<Active> m_active;
};

#endif //SCENEPREVIEWCONTROL_H
