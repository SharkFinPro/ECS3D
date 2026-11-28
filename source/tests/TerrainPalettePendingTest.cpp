#include <gtest/gtest.h>

#include "TerrainAssetUndoFixtures.h"
#include "TerrainPalettePending.h"
#include "ProjectPacker.h"
#include "Replication.h"
#include "terrain/TerrainAddition.h"
#include "terrain/TerrainPalette.h"
#include "terrain/TerrainStore.h"

#include <Protocol.h>
#include <cstdint>
#include <string>
#include <utility>
#include <vector>
#include <uuid.h>

using namespace terrainAssetUndoFixtures;
using Verdict = TerrainPalettePending::Verdict;

namespace {
  constexpr uint64_t p0 = 100;
  constexpr uint64_t p1 = 101;
  constexpr uint64_t p2 = 102;
  constexpr uint64_t foreign = 999;

  std::vector<terrain::TerrainMaterial> named(const std::vector<std::string>& names)
  {
    std::vector<terrain::TerrainMaterial> palette;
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

  // What EditorApp::applyTerrainPalette does: apply locally, track, send. False when the server refuses the edit.
  bool editorEdit(World& world, TerrainPalettePending& pending, std::vector<terrain::TerrainMaterial> palette,
                  uint64_t* sentFromHash = nullptr)
  {
    auto description = *world.editor.store.description(terrainId);
    const auto fromHash = terrain::paletteHash(description.palette);
    description.palette = std::move(palette);
    const auto asset = terrain::paletteReplacementAssetJson(description, fromHash);

    EXPECT_TRUE(replication::applyAddAssetWithTerrain(world.editor.assets, world.editor.scenes, world.editor.components,
                                                      world.editor.store, asset, false));
    pending.record(terrainId, fromHash, terrain::paletteHash(world.editor.store.description(terrainId)->palette));

    if (sentFromHash)
    {
      *sentFromHash = fromHash;
    }

    return replication::applyAddAssetWithTerrain(world.server.assets, world.server.scenes, world.server.components,
                                                 world.server.store, asset, true);
  }

  // What EditorApp::handleSnapshot does around the unpack.
  std::vector<uuids::uuid> editorReceives(World& world, TerrainPalettePending& pending, const net::Message& snapshot)
  {
    ProjectPacker packer(&world.editor.assets, &world.editor.scenes, world.editor.components, &world.editor.store);
    const auto held = pending.hold(world.editor.store);
    packer.unpack(snapshot);

    return pending.reconcile(world.editor.store, held, true);
  }
}

TEST(TerrainPalettePending, ASnapshotWithNothingPendingIsAdopted)
{
  TerrainPalettePending pending;

  EXPECT_FALSE(pending.pending(terrainId));
  EXPECT_EQ(pending.observe(terrainId, p0), Verdict::adopt);
}

TEST(TerrainPalettePending, AStaleSnapshotKeepsTheLocalPaletteAndTheEditConfirmsOnTheNext)
{
  TerrainPalettePending pending;
  pending.record(terrainId, p0, p1);

  EXPECT_EQ(pending.observe(terrainId, p0), Verdict::keepLocal);
  EXPECT_TRUE(pending.pending(terrainId));

  EXPECT_EQ(pending.observe(terrainId, p1), Verdict::confirmed);
  EXPECT_FALSE(pending.pending(terrainId));
  EXPECT_EQ(pending.observe(terrainId, p1), Verdict::adopt);
}

TEST(TerrainPalettePending, AChainOfTwoEditsConfirmsOneStepAtATime)
{
  TerrainPalettePending pending;
  pending.record(terrainId, p0, p1);
  pending.record(terrainId, p1, p2);

  EXPECT_EQ(pending.observe(terrainId, p0), Verdict::keepLocal);
  EXPECT_EQ(pending.observe(terrainId, p1), Verdict::keepLocal);
  EXPECT_TRUE(pending.pending(terrainId));

  EXPECT_EQ(pending.observe(terrainId, p2), Verdict::confirmed);
  EXPECT_FALSE(pending.pending(terrainId));
}

TEST(TerrainPalettePending, AChainConfirmsInOneStepWhenTheNewestResultArrives)
{
  TerrainPalettePending pending;
  pending.record(terrainId, p0, p1);
  pending.record(terrainId, p1, p2);

  EXPECT_EQ(pending.observe(terrainId, p2), Verdict::confirmed);
  EXPECT_FALSE(pending.pending(terrainId));
}

TEST(TerrainPalettePending, APaletteNoEditWasMadeFromOrLeftIsTheServerOnesAndForgetsTheChain)
{
  TerrainPalettePending pending;
  pending.record(terrainId, p0, p1);

  EXPECT_EQ(pending.observe(terrainId, foreign), Verdict::replaced);
  EXPECT_FALSE(pending.pending(terrainId));
  EXPECT_EQ(pending.observe(terrainId, p0), Verdict::adopt);
}

TEST(TerrainPalettePending, ARefusedEditStopsBeingKeptAfterTheSnapshotsAnEditCanOwe)
{
  TerrainPalettePending pending;
  pending.record(terrainId, p0, p1);

  EXPECT_EQ(pending.observe(terrainId, p0), Verdict::keepLocal);
  EXPECT_EQ(pending.observe(terrainId, p0), Verdict::keepLocal);
  EXPECT_EQ(pending.observe(terrainId, p0), Verdict::replaced);
  EXPECT_FALSE(pending.pending(terrainId));
}

TEST(TerrainPalettePending, AnEditThatChangesNothingIsNotTrackedAndClearForgetsEveryTerrain)
{
  TerrainPalettePending pending;
  pending.record(terrainId, p0, p0);
  EXPECT_FALSE(pending.pending(terrainId));

  pending.record(terrainId, p0, p1);
  EXPECT_TRUE(pending.pending(terrainId));

  pending.clear();
  EXPECT_FALSE(pending.pending(terrainId));
}

TEST(TerrainPalettePending, AStaleSnapshotLeavesTheNextEditFromThePaletteTheServerHolds)
{
  World world;
  world.create();
  const auto stale = snapshotOf(world.server);

  TerrainPalettePending pending;
  uint64_t firstFrom = 0;
  ASSERT_TRUE(editorEdit(world, pending, named({ "a" }), &firstFrom));
  const auto serverHash = terrain::paletteHash(world.server.store.description(terrainId)->palette);

  EXPECT_TRUE(editorReceives(world, pending, stale).empty());
  EXPECT_EQ(world.editor.store.description(terrainId)->palette, named({ "a" }));

  uint64_t secondFrom = 0;
  EXPECT_TRUE(editorEdit(world, pending, named({ "a", "b" }), &secondFrom));
  EXPECT_EQ(secondFrom, serverHash);
  EXPECT_NE(secondFrom, firstFrom);
  EXPECT_EQ(world.server.store.description(terrainId)->palette, named({ "a", "b" }));

  EXPECT_TRUE(editorReceives(world, pending, snapshotOf(world.server)).empty());
  EXPECT_FALSE(pending.pending(terrainId));
  EXPECT_EQ(world.editor.store.description(terrainId)->palette, named({ "a", "b" }));
}

TEST(TerrainPalettePending, WithoutTheHoldAStaleSnapshotMakesTheNextEditFromAPaletteTheServerRefuses)
{
  World world;
  world.create();
  const auto stale = snapshotOf(world.server);

  TerrainPalettePending pending;
  ASSERT_TRUE(editorEdit(world, pending, named({ "a" })));

  ProjectPacker packer(&world.editor.assets, &world.editor.scenes, world.editor.components, &world.editor.store);
  packer.unpack(stale);
  ASSERT_TRUE(world.editor.store.description(terrainId)->palette.empty());

  EXPECT_FALSE(editorEdit(world, pending, named({ "b" })));
  EXPECT_EQ(world.server.store.description(terrainId)->palette, named({ "a" }));
}

TEST(TerrainPalettePending, ASnapshotWithAnotherPaletteReplacesTheLocalOneAndNamesTheTerrain)
{
  World world;
  world.create();

  TerrainPalettePending pending;
  ASSERT_TRUE(editorEdit(world, pending, named({ "a" })));

  auto other = *world.server.store.description(terrainId);
  other.palette = named({ "elsewhere" });
  ASSERT_TRUE(world.server.store.applyDescription(other));

  const auto replaced = editorReceives(world, pending, snapshotOf(world.server));
  ASSERT_EQ(replaced.size(), 1u);
  EXPECT_EQ(replaced.front(), terrainId);
  EXPECT_EQ(world.editor.store.description(terrainId)->palette, named({ "elsewhere" }));
  EXPECT_FALSE(pending.pending(terrainId));
}

TEST(TerrainPalettePending, ASnapshotOfAnotherProjectLoadForgetsThePendingEdits)
{
  World world;
  world.create();

  TerrainPalettePending pending;
  ASSERT_TRUE(editorEdit(world, pending, named({ "a" })));

  const auto held = pending.hold(world.editor.store);
  ASSERT_EQ(held.size(), 1u);
  EXPECT_TRUE(pending.reconcile(world.editor.store, held, false).empty());
  EXPECT_FALSE(pending.pending(terrainId));
}
