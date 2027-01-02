#include <gtest/gtest.h>

#include "PreviewRenderGate.h"

#include <uuid.h>

namespace {
  PreviewLook baseLook()
  {
    PreviewLook look;
    look.model = uuids::uuid::from_string("6f1c9a52-9d0e-4f2b-8f57-2a3b4c5d6e7f").value();
    look.distance = 3.0f;
    look.width = 300.0f;
    look.height = 200.0f;
    return look;
  }
}

TEST(PreviewRenderGateTest, TheFirstLookAsksForFramesAndAnUnchangedOneForNone)
{
  PreviewRenderGate gate;

  EXPECT_EQ(gate.frames(baseLook(), false), PreviewRenderGate::settleFrames);

  for (int frame = 0; frame < 100; ++frame)
  {
    EXPECT_EQ(gate.frames(baseLook(), false), 0u);
  }
}

TEST(PreviewRenderGateTest, EveryPartOfTheLookIsAChange)
{
  int mesh = 0;
  const auto changes = {
    +[](PreviewLook& look) { look.model = {}; },
    +[](PreviewLook& look) { look.resetCount = 1; },
    +[](PreviewLook& look) { look.yawDegrees = 1.0f; },
    +[](PreviewLook& look) { look.pitchDegrees = 1.0f; },
    +[](PreviewLook& look) { look.distance = 4.0f; },
    +[](PreviewLook& look) { look.width = 301.0f; },
    +[](PreviewLook& look) { look.height = 201.0f; },
    +[](PreviewLook& look) { look.lightingDetail = 1; },
    +[](PreviewLook& look) { look.rayTracing = true; },
    +[](PreviewLook& look) { look.lodPixelError = 2.0f; },
    +[](PreviewLook& look) { look.lodFinestLevel = 1; },
    +[](PreviewLook& look) { look.meshLodCount = 3; },
    +[](PreviewLook& look) { look.meshFinestResidentLevel = 1; },
    +[](PreviewLook& look) { look.clip = uuids::uuid::from_string("6f1c9a52-9d0e-4f2b-8f57-2a3b4c5d6e7f").value(); },
    +[](PreviewLook& look) { look.clipPhase = 0.5f; },
    +[](PreviewLook& look) { look.registryVersion = 2; }
  };

  for (const auto change : changes)
  {
    PreviewRenderGate gate;
    EXPECT_GT(gate.frames(baseLook(), false), 0u);

    auto look = baseLook();
    change(look);

    EXPECT_GT(gate.frames(look, false), 0u);
    EXPECT_EQ(gate.frames(look, false), 0u);
  }

  PreviewRenderGate gate;
  EXPECT_GT(gate.frames(baseLook(), false), 0u);

  auto reloaded = baseLook();
  reloaded.mesh = &mesh;
  EXPECT_GT(gate.frames(reloaded, false), 0u);
}

TEST(PreviewRenderGateTest, StreamingAsksUntilTheFrameAfterItEnds)
{
  PreviewRenderGate gate;
  EXPECT_GT(gate.frames(baseLook(), false), 0u);

  EXPECT_GT(gate.frames(baseLook(), true), 0u);
  EXPECT_GT(gate.frames(baseLook(), true), 0u);
  EXPECT_GT(gate.frames(baseLook(), false), 0u);
  EXPECT_EQ(gate.frames(baseLook(), false), 0u);
}

TEST(PreviewRenderGateTest, AForgottenGateAsksAgainForTheSameLook)
{
  PreviewRenderGate gate;
  EXPECT_GT(gate.frames(baseLook(), false), 0u);
  EXPECT_EQ(gate.frames(baseLook(), false), 0u);

  gate.forget();

  EXPECT_GT(gate.frames(baseLook(), false), 0u);
}
