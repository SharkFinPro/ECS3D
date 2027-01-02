#ifndef ANIMATORPREVIEW_H
#define ANIMATORPREVIEW_H

#include "AnimatorClipChoices.h"
#include "ClipPreviewClock.h"
#include <AnimationPose.h>
#include <optional>
#include <uuid.h>

// The selected object's Animator clip shown in the stopped viewport. Only a view: nothing is written or sent.
class AnimatorPreview {
public:
  struct Facts {
    std::optional<uuids::uuid> object;   // the selected object, if it has an Animator
    uuids::uuid clip;
    float duration = 0.0f;               // 0: nothing that can be previewed
    float speed = 1.0f;
    bool loop = true;
    bool stopped = true;                 // the scene
  };

  [[nodiscard]] static Facts factsFor(const AssetRegistry& registry, const ObjectManager& objectManager,
                                      const std::optional<uuids::uuid>& selected, const bool stopped)
  {
    Facts facts{ .object = std::nullopt, .clip = {}, .stopped = stopped };
    const auto object = selected ? objectManager.getObjectByUUID(*selected) : nullptr;
    const auto animator = object ? object->getComponent<Animator>(ComponentType::animator) : nullptr;

    if (!animator)
    {
      return facts;
    }

    facts.object = selected;
    facts.clip = animator->getClip();
    facts.speed = animator->getSpeed();
    facts.loop = animator->getLoop();

    const auto clip = registry.animationClip(facts.clip);
    if (clip && animatorClipChoices::targetOf(registry, *object).outcome == animatorClipChoices::Outcome::skeleton)
    {
      facts.duration = clip->clip.duration;
    }

    return facts;
  }

  // Once a frame.
  void update(const Facts& facts, const float deltaSeconds)
  {
    const bool sameObject = facts.object == m_facts.object;
    const bool sameClip = facts.clip == m_facts.clip;
    m_facts = facts;
    m_clock.setDuration(facts.duration);
    m_clock.setLoop(facts.loop);

    if (!sameObject || blockedReason())
    {
      stop();
      return;
    }

    if (!sameClip && m_active)
    {
      startOver();
    }

    m_clock.advance(deltaSeconds, facts.speed);
  }

  void play()
  {
    if (!blockedReason())
    {
      m_active = true;
      m_clock.play(m_facts.speed);
    }
  }

  void pause() { m_clock.pause(); }

  void toggle()
  {
    if (playing())
    {
      pause();
      return;
    }

    play();
  }

  void scrub(const float seconds)
  {
    if (!blockedReason())
    {
      m_active = true;
      m_clock.scrub(seconds);
    }
  }

  // Back to the object at rest.
  void stop()
  {
    m_active = false;
    m_clock.rewind();
  }

  void reset() { *this = {}; }

  // Null when the target can be previewed.
  [[nodiscard]] const char* blockedReason() const
  {
    if (!m_facts.object)
    {
      return "Select an object with an Animator to preview it.";
    }

    if (!m_facts.stopped)
    {
      return "Stop the scene to preview the clip.";
    }

    if (m_facts.clip.is_nil())
    {
      return "Assign a clip to preview it.";
    }

    return m_facts.duration > 0.0f ? nullptr : "This clip cannot be previewed on this model.";
  }

  [[nodiscard]] const std::optional<uuids::uuid>& target() const { return m_facts.object; }

  [[nodiscard]] bool active() const { return m_active; }

  [[nodiscard]] bool playing() const { return m_clock.playing(); }

  [[nodiscard]] float seconds() const { return m_clock.seconds(); }

  [[nodiscard]] float duration() const { return m_clock.duration(); }

  [[nodiscard]] std::optional<AnimatorPreviewPose> shown() const
  {
    if (!m_active)
    {
      return std::nullopt;
    }

    return AnimatorPreviewPose{ *m_facts.object, { m_facts.clip, m_clock.phase() } };
  }

private:
  // The other clip from the end its speed starts at, still playing if it was.
  void startOver()
  {
    const bool wasPlaying = m_clock.playing();
    m_clock.rewind();

    if (m_facts.speed < 0.0f)
    {
      m_clock.scrub(m_clock.duration());
    }

    if (wasPlaying)
    {
      m_clock.play(m_facts.speed);
    }
  }

  Facts m_facts;
  ClipPreviewClock m_clock;
  bool m_active = false;
};

#endif //ANIMATORPREVIEW_H
