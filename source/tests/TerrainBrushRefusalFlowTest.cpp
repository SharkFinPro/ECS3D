#include <gtest/gtest.h>

#include "TerrainBrushSession.h"

#include <scenes/SceneManager.h>
#include <terrain/TerrainBrush.h>
#include <terrain/TerrainChunk.h>
#include <terrain/TerrainEdit.h>
#include <terrain/TerrainEditApply.h>
#include <terrain/TerrainEditEcho.h>
#include <terrain/TerrainGenerators.h>
#include <terrain/TerrainPalette.h>
#include <terrain/TerrainReplication.h>
#include <terrain/TerrainStore.h>
#include <terrain/TerrainTypes.h>
#include <terrain/TerrainViewSync.h>
#include <terrain/TerrainVolume.h>
#include <Protocol.h>

#include <glm/vec3.hpp>
#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <map>
#include <memory>
#include <string>
#include <tuple>
#include <vector>
#include <uuid.h>

namespace {
  constexpr float voxel = 2.5f;
  constexpr int32_t viewConnection = 1;

  const auto terrainId = uuids::uuid::from_string("11111111-1111-1111-1111-111111111111").value();

  std::vector<terrain::TerrainMaterial> threeMaterials()
  {
    std::vector<terrain::TerrainMaterial> palette;

    for (int index = 0; index < 3; ++index)
    {
      palette.push_back({ .name = "m" + std::to_string(index), .color = glm::vec3(0.2f * static_cast<float>(index)) });
    }

    return palette;
  }

  using Hashes = std::map<std::tuple<int32_t, int32_t, int32_t>, uint64_t>;

  Hashes hashesOf(const terrain::TerrainVolume& volume)
  {
    Hashes hashes;

    for (const auto& [coord, chunk] : volume.chunks())
    {
      hashes[{ coord.x, coord.y, coord.z }] = chunk->hash();
    }

    return hashes;
  }

  terrain::RayHit hitAt(const glm::vec3 point)
  {
    terrain::RayHit hit;
    hit.point = point;
    hit.normal = { 0.0f, 1.0f, 0.0f };
    return hit;
  }

  terrain::BrushOp paintOp()
  {
    terrain::BrushOp op;
    op.kind = terrain::BrushOp::Kind::paint;
    op.radius = 10.0f;
    op.strength = 0.8f;
    op.falloff = 0.4f;
    op.material = 2;
    return op;
  }

  // The server applies, restamps a refused brush the way ServerApp::handleTerrainEdit does and echoes; the view
  // predicts through a TerrainBrushSession and follows the echo under the session's hold.
  struct World
  {
    terrain::TerrainStore server;
    terrain::TerrainStore view;
    std::shared_ptr<terrain::TerrainVolume> serverVolume;
    std::shared_ptr<terrain::TerrainVolume> viewVolume;
    terrain::TerrainEditEcho echo;
    terrain::TerrainViewSync sync;
    SceneManager scenes;
    TerrainBrushSession session;
    std::vector<net::Message> toServer;
    bool restamp = true;
    size_t refused = 0;

    World()
    {
      terrain::TerrainDescription description;
      description.uuid = terrainId;
      description.voxelSize = voxel;
      description.palette = threeMaterials();
      serverVolume = server.create(description);
      viewVolume = view.create(description);

      const uint32_t revision = server.nextRevision(terrainId);
      for (const auto& [coord, chunk] : terrain::fillFlat(*serverVolume, { 64, 64 }, 10.0f, 20.0f, 1))
      {
        server.setChunk(terrainId, coord, chunk, revision);
        view.setChunk(terrainId, coord, chunk, revision);
      }
    }

    [[nodiscard]] uint64_t serverHash() const
    {
      return terrain::paletteHash(server.description(terrainId)->palette);
    }

    // Another editor recolors a material: the palette hash moves, no chunk and no revision does.
    void recolorOnServer()
    {
      auto description = *server.description(terrainId);
      const uint64_t before = terrain::paletteHash(description.palette);
      description.palette[1].color = glm::vec3(0.9f);
      ASSERT_TRUE(server.applyDescription(description));
      ASSERT_NE(terrain::paletteHash(server.description(terrainId)->palette), before);
    }

    TerrainBrushSession::Send sender()
    {
      return [this](const net::Message& message) { toServer.push_back(message); };
    }

    void receive(const net::Message& message)
    {
      if (message.getType() == net::MessageType::terrainEdit)
      {
        const auto payload = terrain::unpackTerrainEdit(message);
        ASSERT_TRUE(payload.has_value());
        const terrain::TerrainEditResult result = terrain::applyTerrainEdit(server, *payload);

        if (result.refusal == terrain::TerrainEditRefusal::paletteChanged)
        {
          ++refused;
          if (restamp)
          {
            static_cast<void>(terrain::restampRefusedBrush(server, *payload));
          }
        }
        else
        {
          EXPECT_EQ(result.refusal, terrain::TerrainEditRefusal::none);
        }

        if (!result.changed.empty())
        {
          echo.recordEdit(payload->terrain, result.changed, viewConnection);
        }

        return;
      }

      const auto payload = terrain::unpackTerrainChunks(message);
      ASSERT_TRUE(payload.has_value());
      ASSERT_TRUE(terrain::isChunkRequest(*payload));

      std::vector<terrain::ChunkCoord> coords;
      for (const terrain::ReceivedChunk& entry : payload->entries)
      {
        coords.push_back(entry.coord);
      }

      echo.requestFull(payload->terrain, coords, viewConnection);
    }

    void deliver(const size_t count)
    {
      const size_t take = std::min(count, toServer.size());
      const std::vector<net::Message> batch(toServer.begin(), toServer.begin() + static_cast<std::ptrdiff_t>(take));
      toServer.erase(toServer.begin(), toServer.begin() + static_cast<std::ptrdiff_t>(take));

      for (const net::Message& message : batch)
      {
        receive(message);
      }
    }

    void flushToView()
    {
      std::vector<net::Message> echoed;
      const std::vector<int32_t> connections = { viewConnection };
      echo.flush(server, connections,
                 [&echoed](const int32_t, const net::Message& message) { echoed.push_back(message); });

      for (const net::Message& message : echoed)
      {
        const auto payload = terrain::unpackTerrainChunks(message);
        ASSERT_TRUE(payload.has_value());
        session.confirmChunks(*payload);
        const terrain::ViewApplyOutcome outcome = sync.apply(view, scenes, message, session.holdFor(terrainId));

        if (outcome.request)
        {
          toServer.push_back(*outcome.request);
        }
      }
    }

    void settle()
    {
      for (int round = 0; round < 4; ++round)
      {
        deliver(toServer.size());
        flushToView();
      }
    }

    // A paint stroke stamped with the palette hash at the press. The server has seen deliveredBeforeRecolor of its
    // messages when another editor recolors a material (if recolor), and the rest arrive after.
    void paintStroke(const size_t deliveredBeforeRecolor, const bool recolor)
    {
      const auto send = sender();
      ASSERT_TRUE(session.begin(terrainId, viewVolume, serverHash(), paintOp(), hitAt({ 40.0f, 10.0f, 40.0f }), send));
      session.moveTo(hitAt({ 60.0f, 10.0f, 40.0f }), send);
      session.moveTo(hitAt({ 60.0f, 10.0f, 70.0f }), send);
      ASSERT_GT(toServer.size(), deliveredBeforeRecolor);

      deliver(deliveredBeforeRecolor);

      if (recolor)
      {
        recolorOnServer();
      }

      deliver(toServer.size());
      static_cast<void>(session.end(send));
      settle();
    }

    [[nodiscard]] bool converged() const
    {
      return toServer.empty() && !session.awaitingFinalChunks() && hashesOf(*viewVolume) == hashesOf(*serverVolume);
    }
  };
}

TEST(TerrainBrushRefusalFlowTest, AStrokeRefusedWholeConvergesOnTheServersChunksAfterTheRelease)
{
  World world;
  world.paintStroke(0, true);

  EXPECT_GT(world.refused, 0u);
  EXPECT_TRUE(world.converged());
}

TEST(TerrainBrushRefusalFlowTest, ALaterRefusalMidStrokeConverges)
{
  World world;
  world.paintStroke(1, true);

  EXPECT_GT(world.refused, 0u);
  EXPECT_TRUE(world.converged());
}

TEST(TerrainBrushRefusalFlowTest, AStrokeTheServerAppliesConvergesWithNothingRefused)
{
  World world;
  world.paintStroke(0, false);

  EXPECT_EQ(world.refused, 0u);
  EXPECT_TRUE(world.converged());
}

TEST(TerrainBrushRefusalFlowTest, WithoutTheRestampTheViewKeepsAPredictionTheServerNeverApplied)
{
  World world;
  world.restamp = false;
  world.paintStroke(0, true);

  EXPECT_GT(world.refused, 0u);
  EXPECT_FALSE(world.converged());
}

TEST(TerrainBrushRefusalFlowTest, RestampingARefusedBrushGivesEachHeldChunkInItsBoxOneFreshRevision)
{
  World world;
  terrain::BrushOp op = paintOp();
  op.center = { 40.0f, 10.0f, 40.0f };

  const auto edit = terrain::unpackTerrainEdit(terrain::packBrushEdit(terrainId, 1, op, 0));
  ASSERT_TRUE(edit.has_value());

  const auto box = terrain::chunksTouched(terrain::dirtyBox(*world.serverVolume, op));
  ASSERT_FALSE(box.empty());

  std::map<std::tuple<int32_t, int32_t, int32_t>, uint32_t> before;
  size_t outside = 0;
  for (const auto& [coord, chunk] : world.serverVolume->chunks())
  {
    before[{ coord.x, coord.y, coord.z }] = world.server.revision(terrainId, coord);
    outside += std::ranges::find(box, coord) == box.end() ? 1 : 0;
  }

  ASSERT_GT(outside, 0u);

  const auto restamped = terrain::restampRefusedBrush(world.server, *edit);
  ASSERT_FALSE(restamped.empty());

  const uint32_t fresh = world.server.revision(terrainId, restamped.front());
  EXPECT_EQ(fresh, world.server.nextRevision(terrainId) - 1);

  for (const auto& [coord, chunk] : world.serverVolume->chunks())
  {
    const uint32_t revision = world.server.revision(terrainId, coord);

    if (std::ranges::find(box, coord) != box.end())
    {
      EXPECT_EQ(revision, fresh);
      EXPECT_NE(std::ranges::find(restamped, coord), restamped.end());
    }
    else
    {
      EXPECT_EQ(revision, (before[{ coord.x, coord.y, coord.z }]));
    }
  }

  const auto redistance = terrain::unpackTerrainEdit(
    terrain::packRedistanceEdit(terrainId, 1, terrain::SampleBox{ glm::ivec3(0), glm::ivec3(8) }));
  ASSERT_TRUE(redistance.has_value());
  EXPECT_TRUE(terrain::restampRefusedBrush(world.server, *redistance).empty());

  auto unknown = *edit;
  unknown.terrain = uuids::uuid::from_string("99999999-9999-9999-9999-999999999999").value();
  EXPECT_TRUE(terrain::restampRefusedBrush(world.server, unknown).empty());
}
