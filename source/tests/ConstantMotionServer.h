#ifndef CONSTANTMOTIONSERVER_H
#define CONSTANTMOTIONSERVER_H

#include "DeltaWire.h"
#include "MotionSegments.h"
#include "StateDeltaStream.h"
#include "TestScene.h"
#include "objects/ConstantMotionRunner.h"
#include "objects/Object.h"
#include "objects/ObjectManager.h"
#include "objects/components/ConstantMotion.h"
#include "objects/components/Transform.h"

#include <Protocol.h>
#include <glm/vec3.hpp>
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <vector>

namespace fixtures {

constexpr float motionTickSeconds = 1.0f / 60.0f;

struct MotionFrame {
  std::optional<net::Message> ids;
  std::optional<net::Message> segments;
  std::optional<net::Message> delta;
  uint64_t tick = 0;
};

// A running server with one object moving a unit along x each tick, which sends its motion as segments.
struct MotionServer {
  Scene scene = makeScene();
  std::shared_ptr<Object> mover = addObject(scene, "Mover");
  std::shared_ptr<ConstantMotion> motion = std::make_shared<ConstantMotion>();
  ConstantMotionRunner runner;
  StateDeltaStream stream;
  DeltaWire wire;
  uint64_t tick = 0;
  SceneStatus status = SceneStatus::running;

  MotionServer()
  {
    motion->setVelocity({ 60, 0, 0 });
    mover->addComponent(motion);
    scene.objectManager->start();
  }

  // writes are a script's, after the motion step; earlier ones arrive before it, as editor messages do.
  MotionFrame frame(const std::function<void()>& writes = [] {}, const std::function<void()>& earlier = [] {})
  {
    ++tick;
    earlier();
    if (status == SceneStatus::running)
    {
      runner.step(*scene.objectManager, tick, motionTickSeconds);
    }

    writes();

    const auto changed = runner.sync(*scene.objectManager, tick);
    MotionFrame sent;
    sent.tick = tick;
    sent.delta = stream.next(*scene.objectManager, status, { tick, motionTickSeconds }, &runner);
    sent.segments = stream.buildMotionSegments(changed);
    sent.ids = stream.takeObjectIds();
    wire.deliverIds(sent.ids);

    return sent;
  }

  [[nodiscard]] std::set<std::string> entries(const MotionFrame& sent) const
  {
    const auto listed = sent.delta ? wire.entryUuids(*sent.delta) : std::vector<std::string>{};

    return { listed.begin(), listed.end() };
  }

  [[nodiscard]] glm::vec3 position() const
  {
    return transformOf(mover)->getLocalPosition();
  }
};

}

#endif //CONSTANTMOTIONSERVER_H
