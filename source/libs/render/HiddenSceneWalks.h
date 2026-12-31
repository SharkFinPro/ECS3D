#ifndef HIDDENSCENEWALKS_H
#define HIDDENSCENEWALKS_H

#include "AssetLoadStatus.h"

// Which frames walk and submit the scene. Behind a loading screen nobody sees it, so while models are still being read
// most frames leave their time to the uploads. Walks do not stop: they create render objects, ask for textures and
// submit terrain.
class HiddenSceneWalks {
public:
  static constexpr unsigned framesPerWalk = 8;

  // Once per frame, with the assets as the last one left them.
  [[nodiscard]] bool due(const bool covered, const AssetLoadStatus& assets)
  {
    if (!covered || assets.ready >= assets.total)
    {
      m_framesUntilWalk = 0;
    }
    else if (m_framesUntilWalk > 0)
    {
      --m_framesUntilWalk;
      m_walked = false;
      return false;
    }
    else
    {
      m_framesUntilWalk = framesPerWalk - 1;
    }

    m_walked = true;
    return true;
  }

  // assets after the frame due() last answered for. One that did not walk asked for nothing, so it cannot tell that
  // anything is settled.
  [[nodiscard]] AssetLoadStatus reported(AssetLoadStatus assets) const
  {
    assets.settled = assets.settled && m_walked;
    return assets;
  }

private:
  unsigned m_framesUntilWalk = 0;
  bool m_walked = true;
};

#endif //HIDDENSCENEWALKS_H
