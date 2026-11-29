#include <gtest/gtest.h>

#include "TerrainAssetUndoFixtures.h"
#include "TerrainPalettePending.h"
#include "ProjectPacker.h"
#include "Replication.h"
#include "edits/TerrainSetChunks.h"
#include "terrain/TerrainAddition.h"
#include "terrain/TerrainEdit.h"
#include "terrain/TerrainPalette.h"
#include "terrain/TerrainPaletteAnswer.h"
#include "terrain/TerrainStore.h"

#include <Protocol.h>
#include <cstdint>
#include <span>
#include <string>
#include <utility>
#include <vector>
#include <uuid.h>

using namespace terrainAssetUndoFixtures;
using Outcome = TerrainPalettePending::Outcome;

namespace {
  using Palette = std::vector<terrain::TerrainMaterial>;

  Palette named(const std::vector<std::string>& names)
  {
    Palette palette;
    for (const auto& name : names)
    {
      palette.push_back({ name, {}, {} });
    }

    return palette;
  }

  net::Message snapshotOf(Side& side)
  {
    ProjectPacker packer(&side.assets, &side.scenes, side.components, &side.store);
    net::Message message(net::MessageType::snapshot);
    packer.pack(message);

    return message;
  }

  const Palette& paletteOf(const Side& side)
  {
    return side.store.description(terrainId)->palette;
  }

  // What EditorApp::applyTerrainPalette does (apply locally, track, send) and what ServerApp::handleAddAsset does
  // with the edit; returns the answer the server sends back.
  terrain::PaletteAnswer editorEdit(World& world, TerrainPalettePending& pending, Palette next)
  {
    auto description = *world.editor.store.description(terrainId);
    const auto before = description.palette;
    description.palette = std::move(next);
    const auto asset = terrain::paletteReplacementAssetJson(description, terrain::paletteHash(before));

    EXPECT_TRUE(replication::applyAddAssetWithTerrain(world.editor.assets, world.editor.scenes, world.editor.components,
                                                      world.editor.store, asset, false));

    auto answer = terrain::paletteReplacementOf(asset, world.server.assets, world.server.store);
    EXPECT_TRUE(answer.has_value());
    pending.record(*answer, before);
    answer->accepted = replication::applyAddAssetWithTerrain(world.server.assets, world.server.scenes,
                                                             world.server.components, world.server.store, asset, true);

    return *answer;
  }

  // What EditorApp::handleSnapshot does around the unpack.
  void editorReceives(World& world, TerrainPalettePending& pending, const net::Message& snapshot)
  {
    ProjectPacker packer(&world.editor.assets, &world.editor.scenes, world.editor.components, &world.editor.store);
    const auto held = pending.hold(world.editor.store);
    packer.unpack(snapshot);
    pending.reconcile(world.editor.store, held, true);
  }

  Outcome editorAnswered(World& world, TerrainPalettePending& pending, const terrain::PaletteAnswer& answer)
  {
    return pending.answer(world.editor.store, answer);
  }

  void serverHoldsAnother(World& world, Palette other)
  {
    auto description = *world.server.store.description(terrainId);
    description.palette = std::move(other);
    ASSERT_TRUE(world.server.store.applyDescription(description));
  }
}

TEST(TerrainPalettePending, AStaleSnapshotKeepsTheLocalPaletteSoTheNextEditStartsFromTheServerOnes)
{
  World world;
  world.create();
  const auto stale = snapshotOf(world.server);

  TerrainPalettePending pending;
  const auto first = editorEdit(world, pending, named({ "a" }));
  editorReceives(world, pending, stale);
  EXPECT_EQ(paletteOf(world.editor), named({ "a" }));

  const auto second = editorEdit(world, pending, named({ "a", "b" }));
  EXPECT_EQ(second.fromHash, first.toHash);
  EXPECT_TRUE(second.accepted);
  EXPECT_EQ(paletteOf(world.server), named({ "a", "b" }));
}

TEST(TerrainPalettePending, WithoutTheTrackerAStaleSnapshotMakesTheNextEditRefused)
{
  World world;
  world.create();
  const auto stale = snapshotOf(world.server);

  TerrainPalettePending pending;
  static_cast<void>(editorEdit(world, pending, named({ "a" })));

  ProjectPacker packer(&world.editor.assets, &world.editor.scenes, world.editor.components, &world.editor.store);
  packer.unpack(stale);
  ASSERT_TRUE(paletteOf(world.editor).empty());

  EXPECT_FALSE(editorEdit(world, pending, named({ "b" })).accepted);
}

TEST(TerrainPalettePending, ABurstOfStaleSnapshotsNeverReplacesTheLocalPalette)
{
  World world;
  world.create();
  const auto stale = snapshotOf(world.server);

  TerrainPalettePending pending;
  const auto answer = editorEdit(world, pending, named({ "a" }));

  for (int i = 0; i < 6; ++i)
  {
    editorReceives(world, pending, stale);
    EXPECT_EQ(paletteOf(world.editor), named({ "a" })) << i;
  }

  EXPECT_EQ(editorAnswered(world, pending, answer), Outcome::accepted);
  EXPECT_FALSE(pending.pending(terrainId));
}

TEST(TerrainPalettePending, AnEditAndItsUndoAreAnsweredInOrderAndAStaleOriginalDoesNotConfirmThem)
{
  World world;
  world.create();
  const auto original = snapshotOf(world.server);

  TerrainPalettePending pending;
  const auto edit = editorEdit(world, pending, named({ "a" }));
  const auto undo = editorEdit(world, pending, Palette{});
  EXPECT_EQ(edit.fromHash, undo.toHash);

  editorReceives(world, pending, original);
  EXPECT_EQ(editorAnswered(world, pending, edit), Outcome::accepted);
  EXPECT_TRUE(pending.pending(terrainId));

  editorReceives(world, pending, snapshotOf(world.server));
  EXPECT_EQ(editorAnswered(world, pending, undo), Outcome::accepted);
  EXPECT_FALSE(pending.pending(terrainId));
  EXPECT_TRUE(paletteOf(world.editor).empty());
}

TEST(TerrainPalettePending, TheLastAcceptedAnswerAdoptsTheServerPaletteAnEditThatFailedToApplyLocallyLeftBehind)
{
  World world;
  world.create();

  TerrainPalettePending pending;
  pending.record({ terrainId, terrain::paletteHash({}), 1, false }, paletteOf(world.editor));
  serverHoldsAnother(world, named({ "a" }));
  editorReceives(world, pending, snapshotOf(world.server));
  EXPECT_TRUE(paletteOf(world.editor).empty());

  EXPECT_EQ(editorAnswered(world, pending, { terrainId, terrain::paletteHash({}), 1, true }), Outcome::accepted);
  EXPECT_EQ(paletteOf(world.editor), named({ "a" }));
}

TEST(TerrainPalettePending, ARefusalAdoptsTheServerPaletteAndGivesUpTheEditsBuiltOnTheRefusedOne)
{
  World world;
  world.create();

  TerrainPalettePending pending;
  serverHoldsAnother(world, named({ "elsewhere" }));

  const auto first = editorEdit(world, pending, named({ "a" }));
  const auto second = editorEdit(world, pending, named({ "a", "b" }));
  ASSERT_FALSE(first.accepted);
  ASSERT_FALSE(second.accepted);

  editorReceives(world, pending, snapshotOf(world.server));
  EXPECT_EQ(paletteOf(world.editor), named({ "a", "b" }));

  EXPECT_EQ(editorAnswered(world, pending, first), Outcome::refused);
  EXPECT_EQ(paletteOf(world.editor), named({ "elsewhere" }));

  const auto third = editorEdit(world, pending, named({ "elsewhere", "c" }));
  EXPECT_TRUE(third.accepted);

  EXPECT_EQ(editorAnswered(world, pending, second), Outcome::doomed);
  EXPECT_EQ(paletteOf(world.editor), named({ "elsewhere", "c" }));
  EXPECT_TRUE(pending.pending(terrainId));

  EXPECT_EQ(editorAnswered(world, pending, third), Outcome::accepted);
  EXPECT_FALSE(pending.pending(terrainId));
}

TEST(TerrainPalettePending, ASnapshotWithNothingPendingIsAdoptedAndAnUnmatchedAnswerChangesNothing)
{
  World world;
  world.create();

  TerrainPalettePending pending;
  serverHoldsAnother(world, named({ "elsewhere" }));

  editorReceives(world, pending, snapshotOf(world.server));
  EXPECT_EQ(paletteOf(world.editor), named({ "elsewhere" }));
  EXPECT_EQ(editorAnswered(world, pending, { terrainId, 1, 2, false }), Outcome::none);
  EXPECT_EQ(paletteOf(world.editor), named({ "elsewhere" }));
}

TEST(TerrainPalettePending, ASnapshotOfAnotherProjectLoadAndClearForgetThePendingEdits)
{
  World world;
  world.create();

  TerrainPalettePending pending;
  static_cast<void>(editorEdit(world, pending, named({ "a" })));
  pending.reconcile(world.editor.store, pending.hold(world.editor.store), false);
  EXPECT_FALSE(pending.pending(terrainId));

  static_cast<void>(editorEdit(world, pending, named({ "a", "b" })));
  EXPECT_TRUE(pending.pending(terrainId));
  pending.clear();
  EXPECT_FALSE(pending.pending(terrainId));
}

TEST(TerrainPaletteAnswer, RoundTripsAndRefusesEveryTruncationAndABadFlag)
{
  const terrain::PaletteAnswer answer{ terrainId, 0x0123456789abcdefULL, 0xfedcba9876543210ULL, true };
  const auto message = terrain::packPaletteAnswer(answer);
  EXPECT_EQ(message.getType(), net::MessageType::terrainPaletteAnswer);
  EXPECT_EQ(net::messageTypeName(net::MessageType::terrainPaletteAnswer), "terrainPaletteAnswer");

  const auto back = terrain::unpackPaletteAnswer(message);
  ASSERT_TRUE(back.has_value());
  EXPECT_EQ(back->terrain, terrainId);
  EXPECT_EQ(back->fromHash, answer.fromHash);
  EXPECT_EQ(back->toHash, answer.toHash);
  EXPECT_TRUE(back->accepted);

  const std::vector<uint8_t> bytes(message.bytes().begin(), message.bytes().end());
  for (size_t cut = 1; cut <= bytes.size(); ++cut)
  {
    const net::Message truncated(net::MessageType::terrainPaletteAnswer,
                                 std::span<const uint8_t>(bytes).first(bytes.size() - cut));
    EXPECT_FALSE(terrain::unpackPaletteAnswer(truncated).has_value()) << cut;
  }

  auto longer = bytes;
  longer.push_back(0);
  EXPECT_FALSE(terrain::unpackPaletteAnswer(net::Message(net::MessageType::terrainPaletteAnswer, longer)));

  auto badFlag = bytes;
  badFlag.back() = 2;
  EXPECT_FALSE(terrain::unpackPaletteAnswer(net::Message(net::MessageType::terrainPaletteAnswer, badFlag)));
  EXPECT_FALSE(terrain::unpackPaletteAnswer(net::Message(net::MessageType::terrainEdit, bytes)));

  terrain::PaletteAnswer nil = answer;
  nil.terrain = {};
  EXPECT_FALSE(terrain::unpackPaletteAnswer(terrain::packPaletteAnswer(nil)));
}

TEST(TerrainPaletteAnswer, TheServerAnswersOnlyAPaletteReplacementOfAHeldTerrainAndARemapEdit)
{
  World world;
  world.create();

  auto description = *world.server.store.description(terrainId);
  description.palette = named({ "a" });
  const auto replacement = terrain::paletteReplacementAssetJson(description, 7);
  const auto answer = terrain::paletteReplacementOf(replacement, world.server.assets, world.server.store);
  ASSERT_TRUE(answer.has_value());
  EXPECT_EQ(answer->terrain, terrainId);
  EXPECT_EQ(answer->fromHash, 7u);
  EXPECT_EQ(answer->toHash, terrain::paletteHash(named({ "a" })));
  EXPECT_FALSE(answer->accepted);

  const terrain::TerrainStore emptyStore;
  EXPECT_FALSE(terrain::paletteReplacementOf(replacement, world.server.assets, emptyStore));
  EXPECT_FALSE(terrain::paletteReplacementOf({ { "assetType", "model" }, { "uuid", uuids::to_string(terrainId) } },
                                             world.server.assets, world.server.store));

  terrain::TerrainEditPayload remap;
  remap.terrain = terrainId;
  remap.kind = terrain::TerrainEditKind::remapMaterials;
  remap.paletteHash = 5;
  remap.palette = named({ "b" });
  const auto remapAnswer = terrain::paletteRemapOf(remap);
  ASSERT_TRUE(remapAnswer.has_value());
  EXPECT_EQ(remapAnswer->fromHash, 5u);
  EXPECT_EQ(remapAnswer->toHash, terrain::paletteHash(named({ "b" })));

  remap.kind = terrain::TerrainEditKind::brush;
  EXPECT_FALSE(terrain::paletteRemapOf(remap));
}

TEST(TerrainPalettePending, AnAnswerNamingOtherHashesIsIgnoredWhateverTheQueueHolds)
{
  World world;
  world.create();

  TerrainPalettePending pending;
  const auto first = editorEdit(world, pending, named({ "a" }));

  auto late = first;
  late.fromHash ^= 1;
  EXPECT_EQ(editorAnswered(world, pending, late), Outcome::none);
  late = first;
  late.toHash ^= 1;
  late.accepted = false;
  EXPECT_EQ(editorAnswered(world, pending, late), Outcome::none);
  EXPECT_EQ(paletteOf(world.editor), named({ "a" }));
  EXPECT_TRUE(pending.pending(terrainId));

  EXPECT_EQ(editorAnswered(world, pending, first), Outcome::accepted);

  pending.clear();
  const auto second = editorEdit(world, pending, named({ "a", "b" }));
  EXPECT_EQ(editorAnswered(world, pending, first), Outcome::none);
  EXPECT_TRUE(pending.pending(terrainId));
  EXPECT_EQ(editorAnswered(world, pending, second), Outcome::accepted);
}

TEST(TerrainPalettePending, AnEditNoAnswerEverComesForIsDroppedAfterTheSnapshotCap)
{
  World world;
  world.create();
  const auto snapshot = snapshotOf(world.server);

  TerrainPalettePending pending;
  static_cast<void>(editorEdit(world, pending, named({ "a" })));

  for (size_t i = 0; i < TerrainPalettePending::maxSnapshotsUnanswered; ++i)
  {
    editorReceives(world, pending, snapshot);
    ASSERT_EQ(paletteOf(world.editor), named({ "a" })) << i;
  }

  ProjectPacker packer(&world.editor.assets, &world.editor.scenes, world.editor.components, &world.editor.store);
  const auto held = pending.hold(world.editor.store);
  packer.unpack(snapshot);
  const auto abandoned = pending.reconcile(world.editor.store, held, true);

  ASSERT_EQ(abandoned.size(), 1u);
  EXPECT_EQ(abandoned.front(), terrainId);
  EXPECT_FALSE(pending.pending(terrainId));
  EXPECT_TRUE(paletteOf(world.editor).empty());
}

TEST(TerrainPalettePending, AnAnsweredEditRestartsTheSnapshotCount)
{
  World world;
  world.create();
  const auto snapshot = snapshotOf(world.server);

  TerrainPalettePending pending;
  const auto first = editorEdit(world, pending, named({ "a" }));
  const auto second = editorEdit(world, pending, named({ "a", "b" }));

  for (size_t i = 0; i < TerrainPalettePending::maxSnapshotsUnanswered; ++i)
  {
    editorReceives(world, pending, snapshot);
  }

  EXPECT_EQ(editorAnswered(world, pending, first), Outcome::accepted);
  editorReceives(world, pending, snapshot);
  EXPECT_TRUE(pending.pending(terrainId));
  EXPECT_EQ(paletteOf(world.editor), named({ "a", "b" }));
  EXPECT_EQ(editorAnswered(world, pending, second), Outcome::accepted);
}

TEST(TerrainPalettePending, APaletteStepThatPacksNothingSendsNothingSoNothingIsTracked)
{
  World world;
  world.create();

  edits::TerrainSetChunks invalid;
  invalid.terrain = terrainId;
  invalid.palette = edits::TerrainPaletteStep{};
  invalid.palette->palette = Palette(terrain::maxPaletteSize + 1);
  EXPECT_TRUE(edits::packTerrainStep(invalid, world.editor.store).empty());

  edits::TerrainSetChunks valid = invalid;
  valid.palette->palette = named({ "a" });
  EXPECT_EQ(edits::packTerrainStep(valid, world.editor.store).size(), 1u);
}
