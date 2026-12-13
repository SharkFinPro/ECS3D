#include <gtest/gtest.h>

#include "TestScene.h"
#include <ParticleEffectEdits.h>
#include <Replication.h>
#include <assets/AssetRegistry.h>
#include <edits/EditHistory.h>
#include <edits/RecordEdits.h>
#include <objects/ObjectManager.h>
#include <particles/ParticleEffect.h>
#include <scenes/SceneManager.h>

#include <cstdio>
#include <nlohmann/json.hpp>
#include <string>
#include <vector>

namespace {
  uuids::uuid makeUUID(const unsigned n)
  {
    char text[40];
    std::snprintf(text, sizeof(text), "%08x-0000-0000-0000-000000000000", n);
    return uuids::uuid::from_string(text).value();
  }

  std::string defaultBody()
  {
    ParticleEffect effect;
    effect.layers.emplace_back();

    return effect.serialize().dump();
  }

  struct Commit {
    uuids::uuid uuid;
    std::string name;
    std::string before;
    std::string after;
  };

  class ParticleEffectEditsTest : public testing::Test
  {
  protected:
    void SetUp() override
    {
      m_body = defaultBody();
      m_edits.setPreviewCallback([this](const uuids::uuid&, const std::string&, const std::string& body) {
        m_previews.push_back(body);
      });
      m_edits.setCommitCallback([this](const uuids::uuid& id, const std::string& name, const std::string& before,
                                       const std::string& after) {
        m_commits.push_back({ id, name, before, after });
      });
      m_edits.select(makeUUID(1), "Smoke", m_body);
    }

    // Changes the first layer's rate and reports the edit, as a widget drag frame does.
    void setRate(const float rate)
    {
      m_edits.selectedLayer()->rate = rate;
      m_edits.edited();
    }

    [[nodiscard]] static std::string bodyWithRate(const float rate)
    {
      ParticleEffect effect = *ParticleEffect::loadFromJSON(nlohmann::json::parse(
        defaultBody()), nullptr);
      effect.layers[0].rate = rate;

      return effect.serialize().dump();
    }

    void addLayers(const size_t total)
    {
      while (m_edits.effect()->layers.size() < total)
      {
        ASSERT_TRUE(m_edits.addLayer());
      }
    }

    [[nodiscard]] std::vector<std::string> layerNames() const
    {
      std::vector<std::string> names;
      for (const auto& layer : m_edits.effect()->layers)
      {
        names.push_back(layer.name);
      }

      return names;
    }

    ParticleEffectEdits m_edits;
    std::string m_body;
    std::vector<std::string> m_previews;
    std::vector<Commit> m_commits;
  };
}

TEST_F(ParticleEffectEditsTest, SelectBuildsAWorkingCopyOfTheBody)
{
  ASSERT_NE(m_edits.effect(), nullptr);
  EXPECT_EQ(m_edits.effect()->layers.size(), 1u);
  EXPECT_EQ(m_edits.selectedLayerIndex(), 0u);
}

TEST_F(ParticleEffectEditsTest, ABodyThatDoesNotLoadLeavesNoWorkingCopy)
{
  ParticleEffectEdits other;
  EXPECT_FALSE(other.select(makeUUID(2), "Broken", "not json"));
  EXPECT_EQ(other.effect(), nullptr);

  EXPECT_FALSE(other.select(makeUUID(2), "Broken", "{\"layers\":[]}"));
  EXPECT_EQ(other.effect(), nullptr);

  // Positive control: a loadable body builds one.
  EXPECT_TRUE(other.select(makeUUID(2), "Broken", m_body));
  EXPECT_NE(other.effect(), nullptr);
}

TEST_F(ParticleEffectEditsTest, EditsWhileAWidgetIsActivePreviewEveryTimeAndCommitNothing)
{
  setRate(10.0f);
  setRate(20.0f);
  setRate(30.0f);
  m_edits.endFrame(true);

  EXPECT_EQ(m_previews.size(), 3u);
  EXPECT_TRUE(m_commits.empty());
  EXPECT_TRUE(m_edits.hasPendingChange());
}

TEST_F(ParticleEffectEditsTest, TheFirstIdleFrameCommitsOnceWithTheOriginalAndTheLatestBody)
{
  setRate(10.0f);
  setRate(30.0f);

  m_edits.endFrame(false);

  ASSERT_EQ(m_commits.size(), 1u);
  EXPECT_EQ(m_commits[0].before, m_body);
  EXPECT_EQ(m_commits[0].after, bodyWithRate(30.0f));
  EXPECT_EQ(m_commits[0].uuid, makeUUID(1));
  EXPECT_EQ(m_commits[0].name, "Smoke");

  m_edits.endFrame(false);
  EXPECT_EQ(m_commits.size(), 1u);
}

TEST_F(ParticleEffectEditsTest, SelectingTheEchoedBodyKeepsTheWorkingCopyButADifferentBodyRebuildsIt)
{
  setRate(30.0f);
  m_edits.endFrame(false);
  ASSERT_EQ(m_commits.size(), 1u);

  // A marker only a kept working copy still holds.
  m_edits.selectedLayer()->rate = 99.0f;
  EXPECT_FALSE(m_edits.select(makeUUID(1), "Smoke", m_commits[0].after));
  EXPECT_FLOAT_EQ(m_edits.selectedLayer()->rate, 99.0f);

  // An undo puts the old body back in the registry.
  EXPECT_TRUE(m_edits.select(makeUUID(1), "Smoke", m_commits[0].before));
  EXPECT_FLOAT_EQ(m_edits.selectedLayer()->rate, 50.0f);
}

TEST_F(ParticleEffectEditsTest, AnUnrelatedBodyIsNotAdoptedWhileAChangeIsPending)
{
  setRate(30.0f);

  EXPECT_FALSE(m_edits.select(makeUUID(1), "Smoke", bodyWithRate(30.0f)));
  EXPECT_FALSE(m_edits.select(makeUUID(1), "Smoke", bodyWithRate(5.0f)));
  EXPECT_FLOAT_EQ(m_edits.selectedLayer()->rate, 30.0f);

  // Positive control: once committed, a different body rebuilds.
  m_edits.endFrame(false);
  EXPECT_TRUE(m_edits.select(makeUUID(1), "Smoke", bodyWithRate(5.0f)));
  EXPECT_FLOAT_EQ(m_edits.selectedLayer()->rate, 5.0f);
}

TEST_F(ParticleEffectEditsTest, AnEditBackToTheOriginalBodyCommitsNothing)
{
  setRate(30.0f);
  setRate(50.0f);
  m_edits.endFrame(false);

  EXPECT_EQ(m_previews.size(), 2u);
  EXPECT_TRUE(m_commits.empty());
  EXPECT_FALSE(m_edits.hasPendingChange());

  // Positive control: a changed value does commit.
  setRate(60.0f);
  m_edits.endFrame(false);
  EXPECT_EQ(m_commits.size(), 1u);
}

TEST_F(ParticleEffectEditsTest, SwitchingRecordsCommitsThePendingChangeUnderTheOldRecord)
{
  setRate(30.0f);

  EXPECT_TRUE(m_edits.select(makeUUID(2), "Sparks", m_body));

  ASSERT_EQ(m_commits.size(), 1u);
  EXPECT_EQ(m_commits[0].uuid, makeUUID(1));
  EXPECT_EQ(m_commits[0].name, "Smoke");
  EXPECT_EQ(m_commits[0].after, bodyWithRate(30.0f));

  // The new record starts clean and commits under its own key.
  EXPECT_FALSE(m_edits.hasPendingChange());
  setRate(40.0f);
  m_edits.settle();
  ASSERT_EQ(m_commits.size(), 2u);
  EXPECT_EQ(m_commits[1].uuid, makeUUID(2));
  EXPECT_EQ(m_commits[1].name, "Sparks");
}

TEST_F(ParticleEffectEditsTest, SettleWithNothingPendingCommitsNothing)
{
  m_edits.settle();
  EXPECT_TRUE(m_commits.empty());

  // Positive control.
  setRate(30.0f);
  m_edits.settle();
  EXPECT_EQ(m_commits.size(), 1u);
}

TEST_F(ParticleEffectEditsTest, AddingLayersStopsAtTheLimit)
{
  addLayers(ParticleEffect::maxLayers);
  EXPECT_EQ(m_edits.effect()->layers.size(), ParticleEffect::maxLayers);

  const size_t previews = m_previews.size();
  EXPECT_FALSE(m_edits.addLayer());
  EXPECT_EQ(m_edits.effect()->layers.size(), ParticleEffect::maxLayers);
  EXPECT_EQ(m_previews.size(), previews);
}

TEST_F(ParticleEffectEditsTest, AddedLayersHaveUniqueNamesAndAreSelected)
{
  EXPECT_TRUE(m_edits.addLayer());
  EXPECT_EQ(m_edits.selectedLayerIndex(), 1u);

  ASSERT_TRUE(m_edits.renameLayer(1, "Layer 3"));
  EXPECT_TRUE(m_edits.addLayer());

  const auto names = layerNames();
  ASSERT_EQ(names.size(), 3u);
  EXPECT_EQ(names[1], "Layer 3");
  EXPECT_EQ(names[2], "Layer 4");
}

TEST_F(ParticleEffectEditsTest, TheLastLayerCannotBeRemoved)
{
  EXPECT_FALSE(m_edits.removeLayer(0));
  EXPECT_EQ(m_edits.effect()->layers.size(), 1u);

  // Positive control: with two layers one can go.
  ASSERT_TRUE(m_edits.addLayer());
  EXPECT_TRUE(m_edits.removeLayer(1));
  EXPECT_EQ(m_edits.effect()->layers.size(), 1u);
  EXPECT_EQ(m_edits.selectedLayerIndex(), 0u);
}

TEST_F(ParticleEffectEditsTest, RemovingKeepsTheSelectionOnTheSameLayerOrClampsIt)
{
  addLayers(3);
  m_edits.selectLayer(2);

  EXPECT_TRUE(m_edits.removeLayer(0));
  EXPECT_EQ(m_edits.selectedLayerIndex(), 1u);
  EXPECT_EQ(m_edits.selectedLayer()->name, "Layer 3");

  EXPECT_TRUE(m_edits.removeLayer(1));
  EXPECT_EQ(m_edits.selectedLayerIndex(), 0u);
}

TEST_F(ParticleEffectEditsTest, MovingAtTheEndsDoesNothing)
{
  addLayers(3);
  const auto names = layerNames();
  const size_t previews = m_previews.size();

  EXPECT_FALSE(m_edits.moveLayer(0, -1));
  EXPECT_FALSE(m_edits.moveLayer(2, 1));
  EXPECT_EQ(layerNames(), names);
  EXPECT_EQ(m_previews.size(), previews);

  // Positive controls: moves inside the list swap and carry the selection.
  m_edits.selectLayer(1);
  EXPECT_TRUE(m_edits.moveLayer(1, -1));
  EXPECT_EQ(m_edits.effect()->layers[0].name, names[1]);
  EXPECT_EQ(m_edits.selectedLayerIndex(), 0u);

  EXPECT_TRUE(m_edits.moveLayer(0, 1));
  EXPECT_EQ(layerNames(), names);
  EXPECT_EQ(m_edits.selectedLayerIndex(), 1u);
}

TEST_F(ParticleEffectEditsTest, RenamingCutsLongNamesOnAUtf8Boundary)
{
  // 63 ASCII bytes then a two-byte letter would cross the 64 byte limit.
  const std::string longName = std::string(ParticleLayer::maxNameLength - 1, 'a') + "\xC3\xA9" + "tail";
  ASSERT_TRUE(m_edits.renameLayer(0, longName));
  EXPECT_EQ(m_edits.effect()->layers[0].name, std::string(ParticleLayer::maxNameLength - 1, 'a'));

  // Positive control: a short name is kept whole, accents included.
  ASSERT_TRUE(m_edits.renameLayer(0, "Fl\xC3\xA4mme"));
  EXPECT_EQ(m_edits.effect()->layers[0].name, "Fl\xC3\xA4mme");
}

TEST_F(ParticleEffectEditsTest, RenamingRefusesABlankOrUnchangedName)
{
  EXPECT_FALSE(m_edits.renameLayer(0, ""));
  EXPECT_FALSE(m_edits.renameLayer(0, m_edits.effect()->layers[0].name));
  EXPECT_TRUE(m_previews.empty());

  EXPECT_TRUE(m_edits.renameLayer(0, "Embers"));
  EXPECT_EQ(m_previews.size(), 1u);
}

// The editor's commit path: the preview left the new body in the registry, so the old one goes back before the
// addAsset derives its undo command.
TEST(ParticleEffectCommitPath, TheReplaceAssetCommandUndoesToTheBodyBeforeThePreview)
{
  const fixtures::Scene scene;
  AssetRegistry registry;
  SceneManager sceneManager;

  const auto uuid = makeUUID(7);
  const std::string bodyB = defaultBody();
  ParticleEffect changed = *ParticleEffect::loadFromJSON(nlohmann::json::parse(bodyB), nullptr);
  changed.layers[0].rate = 12.0f;
  const std::string bodyA = changed.serialize().dump();
  ASSERT_NE(bodyA, bodyB);

  const auto asset = [&](const std::string& body) {
    return nlohmann::json{ { "assetType", "particleEffect" }, { "uuid", uuids::to_string(uuid) },
                           { "name", "Smoke" }, { "body", body } };
  };

  registry.registerAsset({ .uuid = uuid, .type = AssetType::ParticleEffect, .path = "Smoke", .body = bodyB });

  // Preview, then the body put back.
  ASSERT_TRUE(replication::applyAddAsset(registry, sceneManager, scene.componentRegistry, asset(bodyA)));
  ASSERT_EQ(registry.getByUUID(uuid)->body, bodyA);
  ASSERT_TRUE(replication::applyAddAsset(registry, sceneManager, scene.componentRegistry, asset(bodyB)));
  ASSERT_EQ(registry.getByUUID(uuid)->body, bodyB);

  auto command = edits::commandForAddAsset(asset(bodyA), registry);
  ASSERT_TRUE(command.has_value());
  EXPECT_EQ(command->kind(), edits::CommandKind::replaceAsset);

  ASSERT_TRUE(replication::applyAddAsset(registry, sceneManager, scene.componentRegistry, asset(bodyA)));

  edits::EditHistory history;
  history.record(std::move(*command));

  const auto undoOutcome = history.undo(*scene.objectManager, &registry);
  ASSERT_TRUE(undoOutcome.ok());
  ASSERT_TRUE(undoOutcome.messagePayload.has_value());
  EXPECT_TRUE(replication::applyAddAsset(registry, sceneManager, scene.componentRegistry,
                                         replication::unpackAddAsset(*undoOutcome.messagePayload)));
  EXPECT_EQ(registry.getByUUID(uuid)->body, bodyB);

  // Positive control: redo brings the edited body back.
  const auto redoOutcome = history.redo(*scene.objectManager, &registry);
  ASSERT_TRUE(redoOutcome.ok());
  ASSERT_TRUE(redoOutcome.messagePayload.has_value());
  EXPECT_TRUE(replication::applyAddAsset(registry, sceneManager, scene.componentRegistry,
                                         replication::unpackAddAsset(*redoOutcome.messagePayload)));
  EXPECT_EQ(registry.getByUUID(uuid)->body, bodyA);
}
