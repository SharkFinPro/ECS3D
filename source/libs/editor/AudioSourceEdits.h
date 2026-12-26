#ifndef AUDIOSOURCEEDITS_H
#define AUDIOSOURCEEDITS_H

#include <objects/components/AudioSource.h>
#include <algorithm>

// The decisions behind the Inspector's Audio Source section, apart from the ImGui drawing.
namespace audioSourceEdits {
  [[nodiscard]] inline const char* groupLabel(const AudioGroup group)
  {
    switch (group)
    {
      case AudioGroup::music: return "Music";
      case AudioGroup::effects: return "Effects";
      case AudioGroup::voice: return "Voice";
      case AudioGroup::ambience: return "Ambience";
    }

    return "";
  }

  // What the closed Group combo shows.
  [[nodiscard]] inline const char* groupPreview(const AudioGroup group, const bool mixed)
  {
    return mixed ? "-" : groupLabel(group);
  }

  // The distance rows follow the primary object, and stay while the selection disagrees so they can be edited.
  [[nodiscard]] inline bool showsDistances(const AudioSource& source, const bool mixedSpatial)
  {
    return source.getSpatial() || mixedSpatial;
  }

  // Sets a field and reports whether it moved. A widget that leaves the primary as it was must not count as an
  // edit, or a multi-selection would take it as a request to copy the primary's clip to every object.
  template <typename Value, typename Argument>
  bool change(AudioSource& source, Value (AudioSource::*getter)() const, void (AudioSource::*setter)(Argument),
              const Value& value)
  {
    const Value before = (source.*getter)();
    (source.*setter)(value);

    return (source.*getter)() != before;
  }

  inline bool changeMaxDistance(AudioSource& source, const float maxDistance)
  {
    // The component keeps a max below the min and reads it as the min, so the hidden value is never stored.
    return change(source, &AudioSource::getMaxDistance, &AudioSource::setMaxDistance,
                  std::max(maxDistance, source.getMinDistance()));
  }
}

#endif //AUDIOSOURCEEDITS_H
