#include <gtest/gtest.h>

#include "TerrainRemapFlowFixtures.h"
#include "edits/EditCommand.h"
#include "edits/EditHistory.h"
#include "edits/TerrainSetChunks.h"
#include "terrain/TerrainBrush.h"
#include "terrain/TerrainEdit.h"
#include "terrain/TerrainEditApply.h"
#include "terrain/TerrainOps.h"
#include "terrain/TerrainPalette.h"
#include "terrain/TerrainStore.h"
#include "terrain/TerrainAddition.h"

#include <glm/vec3.hpp>
#include <cstdint>
#include <functional>
#include <vector>

using namespace remapFlowFixtures;

namespace {
  uint8_t materialAt(const Node& node, const terrain::ChunkCoord coord)
  {
    return node.volume->chunk(coord)->materials().front();
  }

  terrain::BrushOp paintBrush(const uint8_t material)
  {
    terrain::BrushOp op;
    op.kind = terrain::BrushOp::Kind::paint;
    op.center = { 80.0f, 10.0f, 80.0f };
    op.radius = 10.0f;
    op.material = material;
    return op;
  }

  // The messages an undo of the editor's recorded remap sends, packed from the editor's own store.
  std::vector<net::Message> undoMessages(RemapFlow& flow)
  {
    const auto outcome = flow.a.history.undo(*flow.scene.objectManager, nullptr, nullptr, &flow.a.store);
    EXPECT_TRUE(outcome.ok());
    if (!outcome.ok() || !outcome.terrainPayload)
    {
      return {};
    }

    return edits::packTerrainStep(*outcome.terrainPayload, flow.a.store);
  }

  // Sends every undo message through the server's real paths and returns the refusal of the last, the palette half.
  terrain::TerrainEditRefusal sendAll(RemapFlow& flow, const std::vector<net::Message>& messages)
  {
    EXPECT_GE(messages.size(), 2u);
    EXPECT_EQ(messages.back().getType(), net::MessageType::addAsset);

    auto last = terrain::TerrainEditRefusal::none;
    for (const net::Message& message : messages)
    {
      last = flow.send(connA, message);
    }

    flow.settle();
    return last;
  }

  // Another editor's accepted palette change, made from the server's current palette.
  void renameFirstMaterial(RemapFlow& flow)
  {
    auto description = *flow.server.store.description(terrainId);
    const uint64_t from = terrain::paletteHash(description.palette);
    description.palette[0].name = "renamed";

    EXPECT_EQ(flow.send(connB, replication::packAddAsset(terrain::paletteReplacementAssetJson(description, from))),
              terrain::TerrainEditRefusal::none);
  }

  void expectRemapUndoPaletteHalf(const std::function<terrain::TerrainEditRefusal(RemapFlow&)>& remap)
  {
    // Control: with no other palette change the undo's palette half is accepted by the real apply.
    RemapFlow control;
    const Hashes original = hashesOf(*control.server.volume);
    ASSERT_EQ(remap(control), terrain::TerrainEditRefusal::none);
    control.settle();
    ASSERT_NE(control.server.palette(), namedPalette(4));

    EXPECT_EQ(sendAll(control, undoMessages(control)), terrain::TerrainEditRefusal::none);
    EXPECT_EQ(control.server.palette(), namedPalette(4));
    EXPECT_EQ(hashesOf(*control.server.volume), original);

    // Another editor changes the palette after the undo was built: the palette half is refused and the chunks stay
    // applied.
    RemapFlow raced;
    ASSERT_EQ(remap(raced), terrain::TerrainEditRefusal::none);
    raced.settle();
    const auto messages = undoMessages(raced);
    renameFirstMaterial(raced);
    const auto thirdParty = raced.server.palette();
    ASSERT_NE(thirdParty, namedPalette(4));

    EXPECT_EQ(sendAll(raced, messages), terrain::TerrainEditRefusal::paletteChanged);
    EXPECT_EQ(raced.server.palette(), thirdParty);
    EXPECT_EQ(hashesOf(*raced.server.volume), original);
  }
}

TEST(TerrainRemapUndo, ARemoveIsOneEntryWhoseUndoAndRedoMoveChunksAndPaletteTogether)
{
  RemapFlow flow;
  const Hashes original = hashesOf(*flow.server.volume);

  // Remove material 2; its ground becomes material 1 and material 3 moves down to 2.
  ASSERT_EQ(flow.remove(flow.a, connA, 2, 1), terrain::TerrainEditRefusal::none);
  flow.settle();

  EXPECT_EQ(flow.a.history.undoDepth(), 1u);
  EXPECT_EQ(flow.server.palette().size(), 3u);
  EXPECT_EQ(flow.server.palette()[2].name, "m3");
  EXPECT_EQ(materialAt(flow.server, { 0, -3, 0 }), 1);
  EXPECT_EQ(materialAt(flow.server, { 1, -3, 0 }), 2);
  EXPECT_TRUE(flow.requests.empty());
  flow.expectConverged();
  const Hashes removed = hashesOf(*flow.server.volume);
  ASSERT_NE(removed, original);

  const auto undone = flow.step(flow.a, connA, true);
  ASSERT_TRUE(undone.ok());
  flow.settle();

  EXPECT_EQ(hashesOf(*flow.server.volume), original);
  EXPECT_EQ(flow.server.palette(), namedPalette(4));
  EXPECT_FALSE(flow.a.history.canUndo());
  flow.expectConverged();

  const auto redone = flow.step(flow.a, connA, false);
  ASSERT_TRUE(redone.ok());
  flow.settle();

  EXPECT_EQ(hashesOf(*flow.server.volume), removed);
  EXPECT_EQ(flow.server.palette().size(), 3u);
  EXPECT_EQ(flow.a.history.undoDepth(), 1u);
  flow.expectConverged();
}

TEST(TerrainRemapUndo, AMoveIsOneEntryWhoseUndoAndRedoMoveChunksAndPaletteTogether)
{
  RemapFlow flow;
  const Hashes original = hashesOf(*flow.server.volume);

  ASSERT_EQ(flow.move(flow.a, connA, 1, 3), terrain::TerrainEditRefusal::none);
  flow.settle();

  EXPECT_EQ(flow.a.history.undoDepth(), 1u);
  EXPECT_EQ(flow.server.palette()[3].name, "m1");
  EXPECT_EQ(materialAt(flow.server, { 0, -3, 0 }), 1);
  EXPECT_EQ(materialAt(flow.server, { 1, -3, 0 }), 2);
  flow.expectConverged();

  ASSERT_TRUE(flow.step(flow.a, connA, true).ok());
  flow.settle();
  EXPECT_EQ(hashesOf(*flow.server.volume), original);
  EXPECT_EQ(flow.server.palette(), namedPalette(4));
  flow.expectConverged();

  ASSERT_TRUE(flow.step(flow.a, connA, false).ok());
  flow.settle();
  EXPECT_EQ(flow.server.palette()[3].name, "m1");
  EXPECT_EQ(materialAt(flow.server, { 1, -3, 0 }), 2);
  flow.expectConverged();
}

TEST(TerrainRemapUndo, UndoIsRefusedWholeWhenAnotherEditorPaintedARemappedChunk)
{
  RemapFlow flow;
  ASSERT_EQ(flow.remove(flow.a, connA, 1, 0), terrain::TerrainEditRefusal::none);
  flow.settle();

  // Control: the same removal with no paint afterward undoes.
  RemapFlow control;
  ASSERT_EQ(control.remove(control.a, connA, 1, 0), terrain::TerrainEditRefusal::none);
  control.settle();
  EXPECT_TRUE(control.step(control.a, connA, true).ok());

  const auto painted = terrain::applyBrush(*flow.server.volume, paintBrush(2));
  ASSERT_FALSE(painted.empty());
  const uint64_t serverHash = terrain::paletteHash(flow.server.palette());
  ASSERT_EQ(flow.send(connB, terrain::packBrushEdit(terrainId, 1, paintBrush(2), serverHash)),
            terrain::TerrainEditRefusal::none);
  flow.settle();
  flow.expectConverged();

  const Hashes before = hashesOf(*flow.server.volume);
  const auto palette = flow.server.palette();

  const auto refused = flow.step(flow.a, connA, true);
  EXPECT_EQ(refused.result, edits::HistoryResult::targetChanged);
  EXPECT_FALSE(flow.a.history.canUndo());
  flow.settle();

  EXPECT_EQ(hashesOf(*flow.server.volume), before);
  EXPECT_EQ(flow.server.palette(), palette);
  flow.expectConverged();
}

TEST(TerrainRemapUndo, ARemoveAndAMoveRacingFromTwoEditorsRefuseTheSecondAndItsViewConverges)
{
  RemapFlow flow;

  // Both edits are built on the same palette; A's reaches the server first.
  auto moveResult = TerrainPaletteEditor::move(flow.a.palette(), 0, 3);
  auto removeResult = TerrainPaletteEditor::remove(flow.b.palette(), 2, 1);
  auto movePrediction = edits::predictTerrainRemap(terrainId, flow.a.store, *moveResult.remap, moveResult.palette);
  auto removePrediction = edits::predictTerrainRemap(terrainId, flow.b.store, *removeResult.remap,
                                                     removeResult.palette);
  ASSERT_TRUE(movePrediction.has_value());
  ASSERT_TRUE(removePrediction.has_value());
  flow.a.history.record(std::move(movePrediction->command));
  flow.b.history.record(std::move(removePrediction->command));

  EXPECT_EQ(flow.send(connA, movePrediction->message), terrain::TerrainEditRefusal::none);
  const Hashes moved = hashesOf(*flow.server.volume);
  EXPECT_EQ(flow.send(connB, removePrediction->message), terrain::TerrainEditRefusal::paletteChanged);
  flow.settle();

  EXPECT_EQ(hashesOf(*flow.server.volume), moved);
  EXPECT_EQ(flow.server.palette().size(), 4u);
  EXPECT_EQ(flow.server.palette()[3].name, "m0");
  flow.expectConverged();

  // B's recorded entry no longer matches the terrain, so its undo is refused rather than applied.
  EXPECT_EQ(flow.step(flow.b, connB, true).result, edits::HistoryResult::targetChanged);
  EXPECT_TRUE(flow.step(flow.a, connA, true).ok());
  flow.settle();
  EXPECT_EQ(flow.server.palette(), namedPalette(4));
  flow.expectConverged();
}

TEST(TerrainRemapUndo, ARemapABrushOvertookOnTheSamePaletteStillConverges)
{
  RemapFlow flow;
  const auto moveResult = TerrainPaletteEditor::move(flow.a.palette(), 1, 3);
  auto prediction = edits::predictTerrainRemap(terrainId, flow.a.store, *moveResult.remap, moveResult.palette);
  ASSERT_TRUE(prediction.has_value());
  flow.a.history.record(std::move(prediction->command));

  // B adds material 3 before the server sees A's move, so A predicted from a volume the server no longer holds.
  terrain::BrushOp add = paintBrush(3);
  add.kind = terrain::BrushOp::Kind::add;
  terrain::commit(*flow.b.volume, terrain::applyBrush(*flow.b.volume, add));
  const uint64_t serverHash = terrain::paletteHash(flow.server.palette());
  ASSERT_EQ(flow.send(connB, terrain::packBrushEdit(terrainId, 1, add, serverHash)),
            terrain::TerrainEditRefusal::none);
  EXPECT_EQ(flow.send(connA, prediction->message), terrain::TerrainEditRefusal::none);
  flow.settle();

  EXPECT_TRUE(flow.requests.empty());
  EXPECT_GT(flow.fullEntries[connA], 0u);
  EXPECT_EQ(flow.server.palette()[3].name, "m1");
  flow.expectConverged();

  // A's entry was recorded from the stale volume, so it no longer describes the terrain and is refused whole.
  EXPECT_EQ(flow.step(flow.a, connA, true).result, edits::HistoryResult::targetChanged);
  flow.expectConverged();
}

TEST(TerrainRemapUndo, TheUndoOfARemoveHasItsPaletteHalfCheckedByTheServersRealApply)
{
  expectRemapUndoPaletteHalf([](RemapFlow& flow) { return flow.remove(flow.a, connA, 2, 1); });
}

TEST(TerrainRemapUndo, TheUndoOfAMoveHasItsPaletteHalfCheckedByTheServersRealApply)
{
  expectRemapUndoPaletteHalf([](RemapFlow& flow) { return flow.move(flow.a, connA, 1, 3); });
}
