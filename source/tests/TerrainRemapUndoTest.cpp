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
#include <memory>
#include <string>
#include <tuple>
#include <utility>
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

  terrain::TerrainEditRefusal sendBrush(RemapFlow& flow, const terrain::BrushOp& op)
  {
    return flow.send(connB, terrain::packBrushEdit(terrainId, 1, op, terrain::paletteHash(flow.server.palette())));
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
}

namespace {
  // A buried chunk of only material 0, and one that alternates 0 and 2, on the server and both views.
  void addBuriedChunks(RemapFlow& flow)
  {
    std::vector<uint8_t> mixed(terrain::samplesPerChunk);
    for (size_t i = 0; i < mixed.size(); ++i)
    {
      mixed[i] = i % 2 == 0 ? 0 : 2;
    }

    const std::vector<std::pair<terrain::ChunkCoord, std::shared_ptr<const terrain::TerrainChunk>>> chunks{
      { { 2, -3, 0 }, terrain::TerrainChunk::uniform(-100, 0) },
      { { 3, -3, 0 }, terrain::TerrainChunk::dense(std::vector<int16_t>(terrain::samplesPerChunk, -100), mixed) }
    };

    const uint32_t revision = flow.server.store.nextRevision(terrainId);
    for (const auto& [coord, chunk] : chunks)
    {
      ASSERT_NE(chunk, nullptr);
      for (Node* node : { &flow.server, &flow.a, &flow.b })
      {
        ASSERT_TRUE(node->store.setChunk(terrainId, coord, chunk, revision));
      }
    }
  }
}

TEST(TerrainRemapUndo, AnUndoRestoresChunksTheRemovalLeftUnchangedWhenTheReplacementFollowsTheRemovedIndex)
{
  const std::vector<std::tuple<size_t, size_t>> removals{ { 0, 1 }, { 2, 3 } };

  for (const auto& [removed, replacement] : removals)
  {
    SCOPED_TRACE("remove " + std::to_string(removed) + " into " + std::to_string(replacement));
    RemapFlow flow;
    addBuriedChunks(flow);
    const Hashes original = hashesOf(*flow.server.volume);
    ASSERT_EQ(hashesOf(*flow.a.volume), original);

    ASSERT_EQ(flow.remove(flow.a, connA, removed, replacement), terrain::TerrainEditRefusal::none);
    flow.settle();
    ASSERT_NE(hashesOf(*flow.server.volume), original);
    flow.expectConverged();

    ASSERT_TRUE(flow.step(flow.a, connA, true).ok());
    EXPECT_EQ(hashesOf(*flow.a.volume), original);
    flow.settle();

    EXPECT_EQ(hashesOf(*flow.server.volume), original);
    EXPECT_EQ(flow.server.palette(), namedPalette(4));
    flow.expectConverged();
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
  EXPECT_EQ(materialAt(flow.server, { 0, -3, 0 }), 2);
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

TEST(TerrainRemapUndo, AMoveIsUndoneByOneRemapMessageWithNoChunksOrAddAsset)
{
  RemapFlow flow;
  const Hashes original = hashesOf(*flow.server.volume);
  ASSERT_EQ(flow.move(flow.a, connA, 1, 3), terrain::TerrainEditRefusal::none);
  flow.settle();

  const auto outcome = flow.a.history.undo(*flow.scene.objectManager, nullptr, nullptr, &flow.a.store);
  ASSERT_TRUE(outcome.ok());
  ASSERT_TRUE(outcome.terrainPayload.has_value());
  EXPECT_TRUE(outcome.terrainPayload->chunks.empty());

  const auto messages = edits::packTerrainStep(*outcome.terrainPayload, flow.a.store);
  ASSERT_EQ(messages.size(), 1u);
  EXPECT_EQ(messages[0].getType(), net::MessageType::terrainEdit);
  const auto sent = terrain::unpackTerrainEdit(messages[0]);
  ASSERT_TRUE(sent.has_value());
  EXPECT_EQ(sent->kind, terrain::TerrainEditKind::remapMaterials);
  EXPECT_TRUE(sent->restore.chunks.empty());

  EXPECT_EQ(flow.send(connA, messages[0]), terrain::TerrainEditRefusal::none);
  flow.settle();
  EXPECT_EQ(hashesOf(*flow.server.volume), original);
  EXPECT_EQ(flow.server.palette(), namedPalette(4));
}

TEST(TerrainRemapUndo, GroundPaintedAfterARemovalKeepsItsMaterialWhenTheRemovalIsUndone)
{
  // Control: the same paint of material 3 with no removal at all.
  RemapFlow control;
  const Hashes original = hashesOf(*control.server.volume);
  ASSERT_EQ(sendBrush(control, paintBrush(3)), terrain::TerrainEditRefusal::none);
  const Hashes expected = hashesOf(*control.server.volume);
  ASSERT_NE(expected, original);

  // Remove material 1 (its ground becomes 0, so m3 is now index 2) and paint m3 by its new index.
  RemapFlow flow;
  ASSERT_EQ(flow.remove(flow.a, connA, 1, 0), terrain::TerrainEditRefusal::none);
  flow.settle();
  ASSERT_EQ(sendBrush(flow, paintBrush(2)), terrain::TerrainEditRefusal::none);
  flow.settle();
  flow.expectConverged();

  ASSERT_TRUE(flow.step(flow.a, connA, true).ok());
  EXPECT_EQ(hashesOf(*flow.a.volume), hashesOf(*flow.server.volume));
  flow.settle();

  EXPECT_EQ(hashesOf(*flow.server.volume), expected);
  EXPECT_EQ(flow.server.palette(), namedPalette(4));
  EXPECT_EQ(materialAt(flow.server, { 0, -3, 0 }), 2);
  flow.expectConverged();
}

TEST(TerrainRemapUndo, AnUndoMadeOnAStalePaletteIsRefusedWholeAndTheViewIsRepaired)
{
  RemapFlow flow;
  ASSERT_EQ(flow.remove(flow.a, connA, 2, 1), terrain::TerrainEditRefusal::none);
  flow.settle();
  const Hashes removed = hashesOf(*flow.server.volume);

  // A builds its undo and predicts it, then B changes the palette before it arrives.
  const auto outcome = flow.a.history.undo(*flow.scene.objectManager, nullptr, nullptr, &flow.a.store);
  ASSERT_TRUE(outcome.ok());
  ASSERT_TRUE(outcome.terrainPayload.has_value());
  const auto messages = edits::packTerrainStep(*outcome.terrainPayload, flow.a.store);
  ASSERT_EQ(messages.size(), 1u);
  ASSERT_TRUE(edits::predictTerrainStep(flow.a.store, *outcome.terrainPayload));
  ASSERT_NE(hashesOf(*flow.a.volume), removed);

  renameFirstMaterial(flow);
  const auto thirdParty = flow.server.palette();
  ASSERT_NE(thirdParty, namedPalette(4));

  EXPECT_EQ(flow.send(connA, messages[0]), terrain::TerrainEditRefusal::paletteChanged);
  flow.settle();

  EXPECT_EQ(hashesOf(*flow.server.volume), removed);
  EXPECT_EQ(flow.server.palette(), thirdParty);
  flow.expectConverged();
}

TEST(TerrainRemapUndo, AnUndoStillAppliesAfterAnotherEditorEditedARecordedChunk)
{
  terrain::BrushOp carve;
  carve.kind = terrain::BrushOp::Kind::subtract;
  carve.center = { 40.0f, -200.0f, 40.0f };
  carve.radius = 30.0f;

  // Control: the same carve with no removal.
  RemapFlow control;
  const Hashes original = hashesOf(*control.server.volume);
  ASSERT_EQ(sendBrush(control, carve), terrain::TerrainEditRefusal::none);
  const Hashes expected = hashesOf(*control.server.volume);
  ASSERT_NE(expected, original);

  // Remove material 2; chunk (0,-3,0) is one the removal recorded, and B carves it afterward.
  RemapFlow flow;
  ASSERT_EQ(flow.remove(flow.a, connA, 2, 1), terrain::TerrainEditRefusal::none);
  flow.settle();
  ASSERT_EQ(sendBrush(flow, carve), terrain::TerrainEditRefusal::none);
  flow.settle();

  EXPECT_TRUE(flow.step(flow.a, connA, true).ok());
  flow.settle();

  EXPECT_EQ(hashesOf(*flow.server.volume), expected);
  EXPECT_EQ(flow.server.palette(), namedPalette(4));
  flow.expectConverged();
}

TEST(TerrainRemapUndo, ARemovalSurvivesAnUndoRedoUndoRoundTrip)
{
  RemapFlow flow;
  const Hashes original = hashesOf(*flow.server.volume);

  ASSERT_EQ(flow.remove(flow.a, connA, 2, 1), terrain::TerrainEditRefusal::none);
  flow.settle();
  const Hashes removed = hashesOf(*flow.server.volume);
  const auto removedPalette = flow.server.palette();

  for (int round = 0; round < 2; ++round)
  {
    ASSERT_TRUE(flow.step(flow.a, connA, true).ok());
    EXPECT_EQ(hashesOf(*flow.a.volume), hashesOf(*flow.server.volume));
    EXPECT_EQ(hashesOf(*flow.server.volume), original);
    EXPECT_EQ(flow.server.palette(), namedPalette(4));

    ASSERT_TRUE(flow.step(flow.a, connA, false).ok());
    EXPECT_EQ(hashesOf(*flow.a.volume), hashesOf(*flow.server.volume));
    EXPECT_EQ(hashesOf(*flow.server.volume), removed);
    EXPECT_EQ(flow.server.palette(), removedPalette);
  }

  ASSERT_TRUE(flow.step(flow.a, connA, true).ok());
  flow.settle();
  EXPECT_EQ(hashesOf(*flow.server.volume), original);
  flow.expectConverged();
  EXPECT_TRUE(flow.requests.empty());
}

TEST(TerrainRemapUndo, ARemoveAndAMoveRacingFromTwoEditorsRefuseTheSecondAndItsViewConverges)
{
  RemapFlow flow;

  // Both edits are built on the same palette; A's reaches the server first.
  auto moveResult = TerrainPaletteEditor::move(flow.a.palette(), 0, 3);
  auto removeResult = TerrainPaletteEditor::remove(flow.b.palette(), 2, 1);
  auto movePrediction = edits::predictTerrainRemap(terrainId, flow.a.store, *moveResult.remap, moveResult.palette,
                                                   moveResult.merged);
  auto removePrediction = edits::predictTerrainRemap(terrainId, flow.b.store, *removeResult.remap,
                                                     removeResult.palette, removeResult.merged);
  ASSERT_TRUE(movePrediction.has_value() && movePrediction->command.has_value());
  ASSERT_TRUE(removePrediction.has_value() && removePrediction->command.has_value());
  flow.a.history.record(std::move(*movePrediction->command));
  flow.b.history.record(std::move(*removePrediction->command));

  EXPECT_EQ(flow.send(connA, movePrediction->message), terrain::TerrainEditRefusal::none);
  const Hashes moved = hashesOf(*flow.server.volume);
  EXPECT_EQ(flow.send(connB, removePrediction->message), terrain::TerrainEditRefusal::paletteChanged);
  flow.settle();

  EXPECT_EQ(hashesOf(*flow.server.volume), moved);
  EXPECT_EQ(flow.server.palette().size(), 4u);
  EXPECT_EQ(flow.server.palette()[3].name, "m0");
  flow.expectConverged();

  // B's recorded entry no longer matches the palette, so its undo is refused rather than applied.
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
  auto prediction = edits::predictTerrainRemap(terrainId, flow.a.store, *moveResult.remap, moveResult.palette,
                                               moveResult.merged);
  ASSERT_TRUE(prediction.has_value() && prediction->command.has_value());
  flow.a.history.record(std::move(*prediction->command));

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

  // The undo is the inverse permutation over every chunk, so A's stale record does not matter.
  EXPECT_TRUE(flow.step(flow.a, connA, true).ok());
  flow.settle();
  EXPECT_EQ(flow.server.palette(), namedPalette(4));
  flow.expectConverged();
}
