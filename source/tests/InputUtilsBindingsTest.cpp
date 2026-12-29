#include <gtest/gtest.h>

#include "ObjectManagerFixtures.h"
#include "TestScene.h"

#include "BindingContext.h"
#include "InputState.h"
#include "InputUtilsBindings.h"
#include "KeyEventLog.h"
#include "Replication.h"

#include "ComponentRegistry.h"
#include "objects/CameraSelection.h"
#include "objects/Object.h"
#include "objects/components/Camera.h"
#include "objects/components/PlayerController.h"
#include "objects/components/Transform.h"

#include <algorithm>
#include <cstdint>
#include <initializer_list>
#include <limits>
#include <memory>
#include <string>
#include <unordered_set>
#include <utility>
#include <uuid.h>

namespace {
  constexpr int32_t slotA = 51;
  constexpr int32_t slotB = 52;
  constexpr int keyW = 87;
  constexpr int keyS = 83;

  std::string uuidOf(const std::shared_ptr<Object>& object)
  {
    return uuids::to_string(object->getUUID());
  }

  class InputUtilsBindingsTest : public ::testing::Test {
  protected:
    void SetUp() override
    {
      scene = fixtures::makeScene();
      BindingContext::setObjectManager(scene.objectManager.get());
      bindings = InputUtilsBindingsProvider::getBindings();

      playerA = addPlayer("playerA", slotA);
      playerB = addPlayer("playerB", slotB);
      uuidA = uuidOf(playerA);
      uuidB = uuidOf(playerB);
    }

    void TearDown() override
    {
      BindingContext::setObjectManager(nullptr);
      BindingContext::clearCursorLocks();
      InputState::removeSlot(slotA);
      InputState::removeSlot(slotB);
      InputState::removeSlot(0);
    }

    std::shared_ptr<Object> addPlayer(const std::string& name, const int32_t slot)
    {
      const auto object = fixtures::addObject(scene, name);
      const auto controller = std::make_shared<PlayerController>();
      object->addComponent(controller);
      controller->setPlayerSlot(slot);
      return object;
    }

    fixtures::Scene scene;
    InputUtilsBindings bindings{};
    std::shared_ptr<Object> playerA;
    std::shared_ptr<Object> playerB;
    std::string uuidA;
    std::string uuidB;
  };

  using Slots = std::unordered_set<int32_t>;

  TEST_F(InputUtilsBindingsTest, ACursorLockWishLocksTheSlotOfTheObjectThatAsked)
  {
    bindings.setCursorLockedForObject(uuidA.c_str(), true);

    EXPECT_TRUE(bindings.isCursorLockedForObject(uuidA.c_str()));
    EXPECT_FALSE(bindings.isCursorLockedForObject(uuidB.c_str()));
    EXPECT_EQ(BindingContext::resolveCursorLockSlots(*scene.objectManager), Slots{ slotA });

    bindings.setCursorLockedForObject(uuidA.c_str(), false);
    EXPECT_EQ(BindingContext::resolveCursorLockSlots(*scene.objectManager), Slots{});

    bindings.setCursorLockedForObject(uuidA.c_str(), true);
    BindingContext::clearCursorLocks();
    EXPECT_EQ(BindingContext::resolveCursorLockSlots(*scene.objectManager), Slots{});
  }

  // A player leaving and rejoining, or switching slots, changes no object, so the object's wish outlives it.
  TEST_F(InputUtilsBindingsTest, AnObjectsWishFollowsItsSlotAndSurvivesUntilAskedOtherwise)
  {
    bindings.setCursorLockedForObject(uuidA.c_str(), true);
    InputState::removeSlot(slotA);
    EXPECT_EQ(BindingContext::resolveCursorLockSlots(*scene.objectManager), Slots{ slotA });

    playerA->getComponent<PlayerController>(ComponentType::playerController)->setPlayerSlot(slotB);
    EXPECT_EQ(BindingContext::resolveCursorLockSlots(*scene.objectManager), Slots{ slotB });
  }

  TEST_F(InputUtilsBindingsTest, ADestroyedObjectsWishIsForgottenAndItsRespawnStartsWithout)
  {
    bindings.setCursorLockedForObject(uuidA.c_str(), true);
    const auto destroyed = playerA->getUUID();

    scene.objectManager->removeObject(playerA);
    scene.objectManager->deleteObjectsMarkedForDeletion();
    const auto respawn = addPlayer("respawn", slotA);

    EXPECT_EQ(BindingContext::resolveCursorLockSlots(*scene.objectManager), Slots{});
    EXPECT_FALSE(BindingContext::isCursorLockWanted(destroyed));
    EXPECT_FALSE(bindings.isCursorLockedForObject(uuidOf(respawn).c_str()));

    bindings.setCursorLockedForObject(uuidOf(respawn).c_str(), true);
    EXPECT_EQ(BindingContext::resolveCursorLockSlots(*scene.objectManager), Slots{ slotA });
  }

  TEST_F(InputUtilsBindingsTest, AnObjectWithoutAPlayerControllerAsksForNoCursorLock)
  {
    const auto plain = fixtures::addObject(scene, "plain");

    bindings.setCursorLockedForObject(uuidOf(plain).c_str(), true);
    bindings.setCursorLockedForObject("not a uuid", true);

    EXPECT_FALSE(bindings.isCursorLockedForObject(uuidOf(plain).c_str()));
    EXPECT_FALSE(BindingContext::isCursorLockWanted(plain->getUUID()));

    bindings.setCursorLockedForObject(uuidA.c_str(), true);
    EXPECT_TRUE(bindings.isCursorLockedForObject(uuidA.c_str()));
  }

  TEST_F(InputUtilsBindingsTest, AWishCanBeWithdrawnWithoutAPlayerController)
  {
    bindings.setCursorLockedForObject(uuidA.c_str(), true);
    playerA->removeComponent(playerA->getComponent<PlayerController>(ComponentType::playerController));
    ASSERT_TRUE(bindings.isCursorLockedForObject(uuidA.c_str()));

    bindings.setCursorLockedForObject(uuidA.c_str(), false);

    EXPECT_FALSE(bindings.isCursorLockedForObject(uuidA.c_str()));
  }

  TEST_F(InputUtilsBindingsTest, APreviewCannotChangeTheRealCursorLockWishes)
  {
    bindings.setCursorLockedForObject(uuidA.c_str(), true);

    {
      const BindingContext::PreviewScope preview(*scene.objectManager);
      EXPECT_FALSE(BindingContext::isCursorLockWanted(playerA->getUUID()));
      bindings.setCursorLockedForObject(uuidB.c_str(), true);
    }

    EXPECT_TRUE(BindingContext::isCursorLockWanted(playerA->getUUID()));
    EXPECT_FALSE(BindingContext::isCursorLockWanted(playerB->getUUID()));
  }

  TEST_F(InputUtilsBindingsTest, EachObjectReadsItsOwnPlayersKeysFocusAndEdges)
  {
    InputState::setKeysPressed(slotA, { keyW });
    InputState::setFocused(slotA, true);
    InputState::setKeysPressed(slotB, { keyS });

    EXPECT_TRUE(bindings.keyIsPressedForObject(uuidA.c_str(), keyW));
    EXPECT_FALSE(bindings.keyIsPressedForObject(uuidA.c_str(), keyS));
    EXPECT_TRUE(bindings.keyIsPressedForObject(uuidB.c_str(), keyS));
    EXPECT_FALSE(bindings.keyIsPressedForObject(uuidB.c_str(), keyW));

    EXPECT_TRUE(bindings.windowIsFocusedForObject(uuidA.c_str()));
    EXPECT_FALSE(bindings.windowIsFocusedForObject(uuidB.c_str()));

    EXPECT_TRUE(bindings.wasKeyPressedThisTickForObject(uuidA.c_str(), keyW));
    EXPECT_FALSE(bindings.wasKeyPressedThisTickForObject(uuidB.c_str(), keyW));
    EXPECT_FALSE(bindings.wasKeyReleasedThisTickForObject(uuidA.c_str(), keyW));

    InputState::commitInputEdges();
    InputState::setKeysPressed(slotA, {});

    EXPECT_FALSE(bindings.wasKeyPressedThisTickForObject(uuidA.c_str(), keyW));
    EXPECT_TRUE(bindings.wasKeyReleasedThisTickForObject(uuidA.c_str(), keyW));
    EXPECT_FALSE(bindings.wasKeyReleasedThisTickForObject(uuidB.c_str(), keyS));
  }

  // What an app's capture sends for one key change, read back the way the server does.
  void receiveKey(const int32_t slot, input::KeyEventLog& log, const int key, const bool down)
  {
    log.record(key, down ? input::keyActionPress : input::keyActionRelease);

    replication::InputStatePayload sent;
    sent.focused = true;
    sent.keyEvents = log.take();
    if (down)
    {
      sent.keysPressed = { key };
    }

    const auto received = replication::parseInputState(replication::buildInputState(sent));
    ASSERT_TRUE(received.has_value());
    InputState::applyMessage(slot, *received);
  }

  TEST_F(InputUtilsBindingsTest, EveryExposedKeyReachesTheScriptAsDownPressedAndReleased)
  {
    input::KeyEventLog log;
    for (const auto& [first, last] : input::exposedKeys)
    {
      for (int key = first; key <= last; ++key)
      {
        // Press and release inside one tick, so only the events can carry the press.
        receiveKey(slotA, log, key, true);
        EXPECT_TRUE(bindings.keyIsPressedForObject(uuidA.c_str(), key)) << key;
        EXPECT_TRUE(bindings.wasKeyPressedThisTickForObject(uuidA.c_str(), key)) << key;
        EXPECT_FALSE(bindings.wasKeyReleasedThisTickForObject(uuidA.c_str(), key)) << key;

        receiveKey(slotA, log, key, false);
        EXPECT_FALSE(bindings.keyIsPressedForObject(uuidA.c_str(), key)) << key;
        EXPECT_TRUE(bindings.wasKeyPressedThisTickForObject(uuidA.c_str(), key)) << key;
        EXPECT_TRUE(bindings.wasKeyReleasedThisTickForObject(uuidA.c_str(), key)) << key;
        InputState::commitInputEdges();
      }
    }
  }

  TEST_F(InputUtilsBindingsTest, ViewSizeIsThePlayersLastUsableViewUntilTheyLeave)
  {
    const auto viewSize = [this](const std::string& uuid) {
      float width = -1.0f;
      float height = -1.0f;
      bindings.viewSizeForObject(uuid.c_str(), &width, &height);
      return std::pair{ width, height };
    };
    const auto receiveView = [](const float width, const float height) {
      replication::InputStatePayload sent;
      sent.focused = true;
      sent.view = replication::InputView{ "", 0.0f, 0.0f, width, height };

      const auto received = replication::parseInputState(replication::buildInputState(sent));
      ASSERT_TRUE(received.has_value());
      if (received->view)
      {
        InputState::setView(slotA, { received->view->camera, received->view->cursorX, received->view->cursorY,
                                     received->view->width, received->view->height });
      }
    };
    const std::pair none{ 0.0f, 0.0f };
    const std::pair sized{ 1280.0f, 720.0f };

    EXPECT_EQ(viewSize(uuidA), none);

    receiveView(1280.0f, 720.0f);
    EXPECT_EQ(viewSize(uuidA), sized);
    EXPECT_EQ(viewSize(uuidB), none);

    receiveView(std::numeric_limits<float>::infinity(), 720.0f);
    receiveView(1280.0f, std::numeric_limits<float>::quiet_NaN());
    EXPECT_EQ(viewSize(uuidA), sized);

    receiveView(-5.0f, 720.0f);
    EXPECT_EQ(viewSize(uuidA), none);

    receiveView(1280.0f, 720.0f);
    InputState::removeSlot(slotA);
    EXPECT_EQ(viewSize(uuidA), none);
  }

  TEST_F(InputUtilsBindingsTest, AKeyHeldAcrossATickIsNeitherPressedNorReleasedThatTick)
  {
    InputState::setKeysPressed(slotA, { keyW });
    ASSERT_TRUE(bindings.wasKeyPressedThisTickForObject(uuidA.c_str(), keyW));
    InputState::commitInputEdges();

    EXPECT_TRUE(bindings.keyIsPressedForObject(uuidA.c_str(), keyW));
    EXPECT_FALSE(bindings.wasKeyPressedThisTickForObject(uuidA.c_str(), keyW));
    EXPECT_FALSE(bindings.wasKeyReleasedThisTickForObject(uuidA.c_str(), keyW));

    // A key that was never down is not released either, though it is not pressed.
    EXPECT_FALSE(bindings.keyIsPressedForObject(uuidA.c_str(), keyS));
    EXPECT_FALSE(bindings.wasKeyPressedThisTickForObject(uuidA.c_str(), keyS));
    EXPECT_FALSE(bindings.wasKeyReleasedThisTickForObject(uuidA.c_str(), keyS));
  }

  TEST_F(InputUtilsBindingsTest, EachObjectReadsItsOwnPlayersMouse)
  {
    InputState::setMouse(slotA, 10.0f, 20.0f, 1.5f, -2.0f, 0.5f, 0b001u);
    InputState::setMouse(slotB, 30.0f, 40.0f, 3.0f, 4.0f, 1.0f, 0b100u);

    float x = 0.0f;
    float y = 0.0f;

    bindings.mousePositionForObject(uuidA.c_str(), &x, &y);
    EXPECT_FLOAT_EQ(x, 10.0f);
    EXPECT_FLOAT_EQ(y, 20.0f);
    bindings.mousePositionForObject(uuidB.c_str(), &x, &y);
    EXPECT_FLOAT_EQ(x, 30.0f);
    EXPECT_FLOAT_EQ(y, 40.0f);

    bindings.mouseDeltaForObject(uuidA.c_str(), &x, &y);
    EXPECT_FLOAT_EQ(x, 1.5f);
    EXPECT_FLOAT_EQ(y, -2.0f);
    bindings.mouseDeltaForObject(uuidB.c_str(), &x, &y);
    EXPECT_FLOAT_EQ(x, 3.0f);
    EXPECT_FLOAT_EQ(y, 4.0f);

    EXPECT_FLOAT_EQ(bindings.scrollForObject(uuidA.c_str()), 0.5f);
    EXPECT_FLOAT_EQ(bindings.scrollForObject(uuidB.c_str()), 1.0f);

    EXPECT_TRUE(bindings.mouseButtonForObject(uuidA.c_str(), 0));
    EXPECT_FALSE(bindings.mouseButtonForObject(uuidA.c_str(), 2));
    EXPECT_TRUE(bindings.mouseButtonForObject(uuidB.c_str(), 2));
    EXPECT_FALSE(bindings.mouseButtonForObject(uuidB.c_str(), 0));
  }

  TEST_F(InputUtilsBindingsTest, EachObjectReadsItsOwnPlayersMouseButtonEdges)
  {
    InputState::setMouse(slotA, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0b001u);

    EXPECT_TRUE(bindings.wasMouseButtonPressedThisTickForObject(uuidA.c_str(), 0));
    EXPECT_FALSE(bindings.wasMouseButtonReleasedThisTickForObject(uuidA.c_str(), 0));
    EXPECT_FALSE(bindings.wasMouseButtonPressedThisTickForObject(uuidA.c_str(), 1));
    EXPECT_FALSE(bindings.wasMouseButtonPressedThisTickForObject(uuidB.c_str(), 0));
    EXPECT_FALSE(bindings.wasMouseButtonPressedThisTickForObject(nullptr, 0));

    InputState::commitInputEdges();
    InputState::setMouse(slotA, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0);

    EXPECT_FALSE(bindings.wasMouseButtonPressedThisTickForObject(uuidA.c_str(), 0));
    EXPECT_TRUE(bindings.wasMouseButtonReleasedThisTickForObject(uuidA.c_str(), 0));
    EXPECT_FALSE(bindings.wasMouseButtonReleasedThisTickForObject(uuidB.c_str(), 0));
    EXPECT_FALSE(bindings.wasMouseButtonReleasedThisTickForObject(nullptr, 0));
  }

  TEST_F(InputUtilsBindingsTest, TheAggregateKeyPressReadsEverySlot)
  {
    EXPECT_FALSE(bindings.wasKeyPressedThisTick(keyW));

    InputState::setKeysPressed(slotA, {});
    InputState::setKeysPressed(slotB, {}, { { keyW, true }, { keyW, false } });

    EXPECT_TRUE(bindings.wasKeyPressedThisTick(keyW));
    EXPECT_FALSE(bindings.wasKeyPressedThisTick(keyS));

    InputState::commitInputEdges();
    EXPECT_FALSE(bindings.wasKeyPressedThisTick(keyW));
  }

  TEST_F(InputUtilsBindingsTest, ObjectsWithoutAPlayerSlotReadNeutralNotSlotZero)
  {
    // A PlayerController's slot defaults to 0, so a lookup that fell back to slot 0 would read this.
    InputState::setKeysPressed(0, { keyW });
    InputState::setFocused(0, true);
    InputState::setMouse(0, 10.0f, 20.0f, 1.5f, -2.0f, 0.5f, 0b001u);

    const auto zeroPlayer = addPlayer("zeroPlayer", 0);
    const auto zeroUuid = uuidOf(zeroPlayer);
    const auto bare = fixtures::addObject(scene, "bare");
    const auto bareUuid = uuidOf(bare);
    const auto unknownUuid = uuids::to_string(objectManagerFixtures::unknownUUID());
    const std::string malformed = "not-a-uuid";

    // Positive control: an object on slot 0 does read that state.
    EXPECT_TRUE(bindings.keyIsPressedForObject(zeroUuid.c_str(), keyW));
    EXPECT_TRUE(bindings.windowIsFocusedForObject(zeroUuid.c_str()));
    EXPECT_TRUE(bindings.mouseButtonForObject(zeroUuid.c_str(), 0));
    EXPECT_FLOAT_EQ(bindings.scrollForObject(zeroUuid.c_str()), 0.5f);

    const char* const badUuids[] = { bareUuid.c_str(), unknownUuid.c_str(), malformed.c_str(), nullptr };
    for (const auto* uuid : badUuids)
    {
      EXPECT_FALSE(bindings.keyIsPressedForObject(uuid, keyW));
      EXPECT_FALSE(bindings.windowIsFocusedForObject(uuid));
      EXPECT_FALSE(bindings.wasKeyPressedThisTickForObject(uuid, keyW));
      EXPECT_FALSE(bindings.wasKeyReleasedThisTickForObject(uuid, keyW));
      EXPECT_FALSE(bindings.mouseButtonForObject(uuid, 0));
      EXPECT_FLOAT_EQ(bindings.scrollForObject(uuid), 0.0f);

      float x = 9.0f;
      float y = 9.0f;
      bindings.mousePositionForObject(uuid, &x, &y);
      EXPECT_FLOAT_EQ(x, 0.0f);
      EXPECT_FLOAT_EQ(y, 0.0f);

      x = 9.0f;
      y = 9.0f;
      bindings.mouseDeltaForObject(uuid, &x, &y);
      EXPECT_FLOAT_EQ(x, 0.0f);
      EXPECT_FLOAT_EQ(y, 0.0f);
    }
  }

  TEST_F(InputUtilsBindingsTest, PerObjectReadsAreNeutralWithoutAnObjectManager)
  {
    InputState::setKeysPressed(slotA, { keyW });
    ASSERT_TRUE(bindings.keyIsPressedForObject(uuidA.c_str(), keyW));

    BindingContext::setObjectManager(nullptr);

    EXPECT_FALSE(bindings.keyIsPressedForObject(uuidA.c_str(), keyW));
  }

  TEST_F(InputUtilsBindingsTest, AggregateBindingsReadEverySlot)
  {
    // Both slots exist, so an aggregate that looked at only one of them would miss the other's state.
    InputState::setKeysPressed(slotA, {});
    InputState::setFocused(slotA, false);
    InputState::setKeysPressed(slotB, {});
    InputState::setFocused(slotB, false);
    EXPECT_FALSE(bindings.keyIsPressed(keyW));
    EXPECT_FALSE(bindings.windowIsFocused());

    for (const auto slot : { slotA, slotB })
    {
      InputState::setKeysPressed(slot, { keyW });
      InputState::setFocused(slot, true);

      EXPECT_TRUE(bindings.keyIsPressed(keyW));
      EXPECT_FALSE(bindings.keyIsPressed(keyS));
      EXPECT_TRUE(bindings.windowIsFocused());

      InputState::setKeysPressed(slot, {});
      InputState::setFocused(slot, false);

      EXPECT_FALSE(bindings.keyIsPressed(keyW));
      EXPECT_FALSE(bindings.windowIsFocused());
    }
  }
}

namespace {
  constexpr float viewWidth = 640.0f;
  constexpr float viewHeight = 360.0f;
  constexpr float cursorX = 500.0f;
  constexpr float cursorY = 100.0f;

  TEST_F(InputUtilsBindingsTest, TheCursorRayMatchesTheCameraRayHelperForThePlayersView)
  {
    const auto cameraObject = fixtures::addObject(scene, "camera", { 1.0f, 2.0f, 3.0f });
    cameraObject->addComponent(std::dynamic_pointer_cast<Camera>(scene.componentRegistry->create("Camera")));
    fixtures::transformOf(cameraObject)->setRotation({ 10.0f, 30.0f, 0.0f });

    InputState::setView(slotA, { uuidOf(cameraObject), cursorX, cursorY, viewWidth, viewHeight });

    float origin[3] = { 9.0f, 9.0f, 9.0f };
    float direction[3] = { 9.0f, 9.0f, 9.0f };
    ASSERT_TRUE(bindings.cursorRayForObject(uuidA.c_str(), origin, direction));

    const auto expected = cameraRayThrough(cameraViewOf(*cameraObject).value(), cursorX, cursorY, viewWidth, viewHeight);
    ASSERT_TRUE(expected.has_value());
    EXPECT_NEAR(origin[0], expected->origin.x, 1e-5f);
    EXPECT_NEAR(origin[1], expected->origin.y, 1e-5f);
    EXPECT_NEAR(origin[2], expected->origin.z, 1e-5f);
    EXPECT_NEAR(direction[0], expected->direction.x, 1e-5f);
    EXPECT_NEAR(direction[1], expected->direction.y, 1e-5f);
    EXPECT_NEAR(direction[2], expected->direction.z, 1e-5f);

    // The other player has no view, so the same call reports nothing for them.
    float otherOrigin[3] = {};
    float otherDirection[3] = {};
    EXPECT_FALSE(bindings.cursorRayForObject(uuidB.c_str(), otherOrigin, otherDirection));
  }

  TEST_F(InputUtilsBindingsTest, TheCursorRayIsAbsentWithoutAPlayerAViewOrAUsableCamera)
  {
    const auto cameraObject = fixtures::addObject(scene, "camera");
    cameraObject->addComponent(std::dynamic_pointer_cast<Camera>(scene.componentRegistry->create("Camera")));
    const auto noCamera = fixtures::addObject(scene, "noCamera");
    const auto bare = fixtures::addObject(scene, "bare");

    const auto tryRay = [&](const char* uuid, float* origin, float* direction) {
      return bindings.cursorRayForObject(uuid, origin, direction);
    };
    const auto viewOf = [&](const std::string& camera) {
      InputState::setView(slotA, { camera, cursorX, cursorY, viewWidth, viewHeight });
    };

    float origin[3];
    float direction[3];
    const auto expectNoRay = [&](const char* uuid) {
      std::fill_n(origin, 3, 7.0f);
      std::fill_n(direction, 3, 7.0f);
      EXPECT_FALSE(tryRay(uuid, origin, direction));
      for (int i = 0; i < 3; ++i)
      {
        EXPECT_FLOAT_EQ(origin[i], 0.0f);
        EXPECT_FLOAT_EQ(direction[i], 0.0f);
      }
    };

    // Positive control: with a camera object and a view, the ray exists.
    viewOf(uuidOf(cameraObject));
    EXPECT_TRUE(tryRay(uuidA.c_str(), origin, direction));

    // No view reported yet.
    InputState::removeSlot(slotA);
    expectNoRay(uuidA.c_str());

    viewOf("");
    expectNoRay(uuidA.c_str());

    viewOf(uuids::to_string(objectManagerFixtures::unknownUUID()));
    expectNoRay(uuidA.c_str());

    viewOf("not-a-uuid");
    expectNoRay(uuidA.c_str());

    viewOf(uuidOf(noCamera));
    expectNoRay(uuidA.c_str());

    // A Camera with no Transform to look from.
    const auto unplacedCamera = fixtures::addObject(scene, "unplacedCamera");
    unplacedCamera->addComponent(std::dynamic_pointer_cast<Camera>(scene.componentRegistry->create("Camera")));
    unplacedCamera->removeComponent(fixtures::transformOf(unplacedCamera));
    viewOf(uuidOf(unplacedCamera));
    expectNoRay(uuidA.c_str());

    // The cursor outside the view.
    InputState::setView(slotA, { uuidOf(cameraObject), -5.0f, cursorY, viewWidth, viewHeight });
    expectNoRay(uuidA.c_str());

    // The asking object is not a player.
    viewOf(uuidOf(cameraObject));
    expectNoRay(uuidOf(bare).c_str());
    expectNoRay(nullptr);
  }
}
