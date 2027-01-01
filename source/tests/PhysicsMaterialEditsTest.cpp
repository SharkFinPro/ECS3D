#include <gtest/gtest.h>

#include <PhysicsMaterialEdits.h>
#include <TerrainPaletteEditor.h>
#include <terrain/TerrainStore.h>

#include <nlohmann/json.hpp>
#include <uuid.h>

#include <string>
#include <vector>

namespace {
  const auto ice = uuids::uuid::from_string("11111111-1111-1111-1111-111111111111").value();
  const auto rubber = uuids::uuid::from_string("22222222-2222-2222-2222-222222222222").value();

  std::string bodyOf(const float friction, const float bounciness)
  {
    return PhysicsMaterial{ friction, bounciness }.serialize().dump();
  }

  class PhysicsMaterialEditsTest : public testing::Test
  {
  protected:
    struct Commit {
      uuids::uuid uuid;
      std::string name;
      std::string body;
    };

    PhysicsMaterialEdits m_edits;
    std::vector<Commit> m_commits;

    void SetUp() override
    {
      m_edits.setCommitCallback([this](const uuids::uuid& uuid, const std::string& name, const std::string& body) {
        m_commits.push_back({ uuid, name, body });
      });
      m_edits.select(ice, "Ice", bodyOf(0.5f, 0.0f));
    }
  };
}

TEST_F(PhysicsMaterialEditsTest, ADragCommitsOnceWhenNoWidgetIsActive)
{
  m_edits.edited({ 0.2f, 0.0f });
  m_edits.endFrame(true);
  m_edits.select(ice, "Ice", bodyOf(0.5f, 0.0f));
  m_edits.edited({ 0.1f, 0.0f });
  EXPECT_TRUE(m_commits.empty());
  EXPECT_TRUE(m_edits.hasPendingChange());

  m_edits.endFrame(false);
  m_edits.endFrame(false);

  ASSERT_EQ(m_commits.size(), 1u);
  EXPECT_EQ(m_commits[0].uuid, ice);
  EXPECT_EQ(m_commits[0].name, "Ice");
  EXPECT_EQ(m_commits[0].body, bodyOf(0.1f, 0.0f));
}

TEST_F(PhysicsMaterialEditsTest, ShowingAnotherMaterialCommitsThePendingChangeToTheOneItWasMadeOn)
{
  m_edits.edited({ 0.5f, 0.75f });
  m_edits.select(rubber, "Rubber", bodyOf(1.0f, 1.0f));

  ASSERT_EQ(m_commits.size(), 1u);
  EXPECT_EQ(m_commits[0].uuid, ice);
  EXPECT_EQ(m_commits[0].body, bodyOf(0.5f, 0.75f));
  ASSERT_NE(m_edits.material(), nullptr);
  EXPECT_EQ(*m_edits.material(), (PhysicsMaterial{ 1.0f, 1.0f }));
}

TEST_F(PhysicsMaterialEditsTest, ValuesAreClampedAndAnUnchangedResultCommitsNothing)
{
  m_edits.edited({ 5000.0f, -1.0f });
  EXPECT_EQ(*m_edits.material(), (PhysicsMaterial{ PhysicsMaterial::maxFriction, 0.0f }));

  m_edits.edited({ 0.5f, 0.0f });
  m_edits.settle();

  EXPECT_TRUE(m_commits.empty());
}

TEST_F(PhysicsMaterialEditsTest, ABodyChangedUnderneathReplacesTheShownValuesAndABrokenOneShowsNone)
{
  m_edits.select(ice, "Ice", bodyOf(0.25f, 0.5f));
  ASSERT_NE(m_edits.material(), nullptr);
  EXPECT_EQ(*m_edits.material(), (PhysicsMaterial{ 0.25f, 0.5f }));

  m_edits.select(ice, "Ice", "not json");
  EXPECT_EQ(m_edits.material(), nullptr);

  m_edits.edited({ 0.1f, 0.1f });
  m_edits.settle();
  EXPECT_TRUE(m_commits.empty());
}

TEST(PhysicsMaterialEdits, ATerrainPaletteEntryTakesAndClearsAMaterial)
{
  const auto albedo = uuids::uuid::from_string("22222222-2222-4222-8222-222222222222").value();
  const auto material = uuids::uuid::from_string("44444444-4444-4444-8444-444444444444").value();
  const std::vector<terrain::TerrainMaterial> palette{ { "m0", albedo, {} }, { "m1", albedo, {} } };

  const auto physics = TerrainPaletteEditor::setPhysicsMaterial(palette, 1, material);
  ASSERT_TRUE(physics.ok());
  EXPECT_EQ(physics.palette[1].physicsMaterial, material);
  EXPECT_TRUE(physics.palette[0].physicsMaterial.is_nil());
  EXPECT_EQ(physics.palette[1].albedoTexture, albedo);
  EXPECT_FALSE(TerrainPaletteEditor::setPhysicsMaterial(palette, 2, material).ok());
  EXPECT_TRUE(TerrainPaletteEditor::setPhysicsMaterial(physics.palette, 1, {}).palette[1].physicsMaterial.is_nil());
}
