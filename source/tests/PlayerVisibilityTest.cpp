#include <gtest/gtest.h>

#include "TestScene.h"

#include "PlayerViews.h"
#include "objects/Object.h"
#include "objects/components/Camera.h"
#include "objects/components/ModelRenderer.h"
#include "objects/components/ParticleEmitter.h"
#include "objects/components/PlayerController.h"

#include <Protocol.h>
#include <nlohmann/json.hpp>
#include <cstdint>
#include <memory>
#include <optional>

namespace {
  // Stands in for vke::ViewMask.
  struct Views {
    uint32_t bits = ~0u;

    [[nodiscard]] Views without(const Views other) const
    {
      return { bits & ~other.bits };
    }
  };

  constexpr uint32_t ownBit = 1u << 2;

  // A client of the slot, looking through its own player's camera.
  std::optional<PlayerViewer<Views>> viewerOfSlot(const std::optional<int32_t> slot)
  {
    return PlayerViewer<Views>{ slot, slot, Views{ ownBit } };
  }

  void addCamera(const std::shared_ptr<Object>& object)
  {
    object->addComponent(std::make_shared<Camera>());
  }

  // The bits drawn in, with no value for an object the viewer does not see.
  std::optional<uint32_t> drawnBits(const PlayerVisibility& visibility, const Object& object,
                                    const std::optional<PlayerViewer<Views>>& viewer)
  {
    const auto views = drawnViews(visibility, object, viewer, Views{});

    return views ? std::optional(views->bits) : std::nullopt;
  }

  void addController(const std::shared_ptr<Object>& object, const int32_t slot)
  {
    const auto controller = std::make_shared<PlayerController>();
    controller->setPlayerSlot(slot);
    object->addComponent(controller);
  }

  template <typename T>
  void unpackInto(T& component, const net::Message& message)
  {
    net::MessageReader reader(message);
    static_cast<void>(reader.read<ComponentType>());
    component.unpack(reader);
  }

  template <typename T>
  void expectRoundTrips()
  {
    const PlayerVisibility changed{ true, (uint64_t{1} << 63) | 5u };
    T source;
    source.setVisibility(changed);

    T loaded;
    loaded.loadFromJSON(nlohmann::json::parse(source.serialize().dump()));
    EXPECT_EQ(loaded.getVisibility(), changed);

    net::Message message(net::MessageType::undefined);
    source.pack(message);
    T unpacked;
    unpackInto(unpacked, message);
    EXPECT_EQ(unpacked.getVisibility(), changed);
  }
}

TEST(PlayerVisibility, EveryoneIncludesSlotsTheMaskHasNoBitFor)
{
  const PlayerVisibility visibility;

  for (const auto slot : { 0, 63, 64, 255 })
  {
    EXPECT_TRUE(visibility.isVisibleTo(slot)) << slot;
  }

  EXPECT_TRUE(visibility.isVisibleTo(std::nullopt));
}

TEST(PlayerVisibility, APartialMaskShowsOnlyTheSlotsItNames)
{
  const PlayerVisibility visibility{ false, (uint64_t{1} << 63) | 2u };

  EXPECT_TRUE(visibility.isVisibleTo(1));
  EXPECT_TRUE(visibility.isVisibleTo(63));
  EXPECT_FALSE(visibility.isVisibleTo(0));
  EXPECT_FALSE(visibility.isVisibleTo(64));
  EXPECT_FALSE(visibility.isVisibleTo(65));
  EXPECT_FALSE(visibility.isVisibleTo(-1));
  EXPECT_FALSE(visibility.isVisibleTo(std::nullopt));
}

TEST(PlayerViews, TheNearestControllerDecidesWhoOwnsAnObject)
{
  auto scene = fixtures::makeScene();
  const auto player = fixtures::addObject(scene, "Player");
  const auto rider = fixtures::addChildObject(scene, "Rider", player);
  const auto hat = fixtures::addChildObject(scene, "Hat", rider);
  const auto crate = fixtures::addObject(scene, "Crate");
  addController(player, 1);

  EXPECT_EQ(owningPlayer(*player), 1);
  EXPECT_EQ(owningPlayer(*hat), 1);
  EXPECT_EQ(owningPlayer(*crate), std::nullopt);

  addController(rider, 2);
  EXPECT_EQ(owningPlayer(*hat), 2);
}

TEST(PlayerViews, TheCameraInUseBelongsToThePlayerAboveIt)
{
  auto scene = fixtures::makeScene();
  const auto player = fixtures::addObject(scene, "Player");
  const auto head = fixtures::addChildObject(scene, "Head", player);
  const auto deathCamera = fixtures::addObject(scene, "Death camera");
  addController(player, 1);
  addCamera(head);
  addCamera(deathCamera);
  const auto& objects = *scene.objectManager;

  EXPECT_EQ(cameraPlayerOf(objects, head->getUUID()), 1);
  EXPECT_EQ(cameraPlayerOf(objects, deathCamera->getUUID()), std::nullopt);
  // Nothing to look through is free-fly.
  EXPECT_EQ(cameraPlayerOf(objects, player->getUUID()), std::nullopt);
  // With no request, the first active camera in tree order.
  EXPECT_EQ(cameraPlayerOf(objects, std::nullopt), 1);
}

TEST(PlayerViews, TheOwnersBodyShowsThroughACameraThatIsNotTheirs)
{
  auto scene = fixtures::makeScene();
  const auto player = fixtures::addObject(scene, "Player");
  addController(player, 1);
  const PlayerVisibility hidden{ true, PlayerVisibility::everyPlayer };
  const auto through = [](const std::optional<int32_t> cameraPlayer)
  {
    return std::optional(PlayerViewer<Views>{ 1, cameraPlayer, Views{ ownBit } });
  };

  EXPECT_EQ(drawnBits(hidden, *player, through(1)), ~ownBit);
  EXPECT_EQ(drawnBits(hidden, *player, through(std::nullopt)), ~0u);
  EXPECT_EQ(drawnBits(hidden, *player, through(0)), ~0u);
}

TEST(PlayerViews, HiddenFromOwnCameraLeavesOnlyTheOwnersViewOut)
{
  auto scene = fixtures::makeScene();
  const auto player = fixtures::addObject(scene, "Player");
  addController(player, 1);
  const PlayerVisibility hidden{ true, PlayerVisibility::everyPlayer };

  EXPECT_EQ(drawnBits(hidden, *player, viewerOfSlot(1)), ~ownBit);
  EXPECT_EQ(drawnBits(hidden, *player, viewerOfSlot(0)), ~0u);
  EXPECT_EQ(drawnBits(hidden, *player, viewerOfSlot(std::nullopt)), ~0u);
  EXPECT_EQ(drawnBits(PlayerVisibility{}, *player, viewerOfSlot(1)), ~0u);
}

TEST(PlayerViews, AnObjectHiddenFromTheViewerIsNotDrawnAndTheEditorSeesEverything)
{
  auto scene = fixtures::makeScene();
  const auto object = fixtures::addObject(scene, "Secret");
  addController(object, 0);
  const PlayerVisibility onlySlotOne{ true, 2u };

  EXPECT_EQ(drawnBits(onlySlotOne, *object, viewerOfSlot(0)), std::nullopt);
  EXPECT_EQ(drawnBits(onlySlotOne, *object, viewerOfSlot(1)), ~0u);
  EXPECT_EQ(drawnBits(onlySlotOne, *object, std::nullopt), ~0u);
}

TEST(PlayerVisibility, ModelRendererAndParticleEmitterRoundTripIt)
{
  expectRoundTrips<ModelRenderer>();
  expectRoundTrips<ParticleEmitter>();
}

TEST(PlayerVisibility, AFileWithoutTheKeysShowsTheModelToEveryone)
{
  ModelRenderer renderer;
  auto data = renderer.serialize();
  data.erase("hiddenFromOwnCamera");
  data.erase("visibleToPlayers");
  renderer.setVisibility({ true, 1u });

  renderer.loadFromJSON(data);

  EXPECT_EQ(renderer.getVisibility(), PlayerVisibility{});
}

TEST(PlayerVisibility, AMaskThatIsNotAnUnsignedNumberIsRefused)
{
  ParticleEmitter emitter;

  for (const auto& bad : { nlohmann::json(-1), nlohmann::json(1.5), nlohmann::json("all") })
  {
    auto data = emitter.serialize();
    data["visibleToPlayers"] = bad;
    data["speed"] = 3.0;

    EXPECT_THROW(emitter.loadFromJSON(data), RefusedPayload) << bad.dump();
    EXPECT_EQ(emitter.getSpeed(), 1.0f);
  }
}

TEST(PlayerVisibility, AScriptChangeToAnEmitterRevertsOnStop)
{
  ParticleEmitter emitter;
  emitter.start();
  emitter.setVisibility({ true, 1u });
  EXPECT_EQ(emitter.getVisibility(), (PlayerVisibility{ true, 1u }));

  emitter.stop();

  EXPECT_EQ(emitter.getVisibility(), PlayerVisibility{});
}
