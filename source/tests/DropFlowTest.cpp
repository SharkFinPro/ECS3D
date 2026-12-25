#include <gtest/gtest.h>

#include <DropFlow.h>

#include <filesystem>
#include <fstream>
#include <memory>
#include <random>
#include <string>
#include <system_error>
#include <vector>

namespace {
  namespace fs = std::filesystem;

  using Paths = std::vector<std::string>;

  class DropFlowTest : public testing::Test {
  protected:
    void SetUp() override
    {
      const auto* info = testing::UnitTest::GetInstance()->current_test_info();
      std::random_device device;
      m_dir = fs::temp_directory_path() / ("ecs3d_drop_flow_" + std::string(info->name()) + "_"
        + std::to_string(device()));
      m_root = m_dir / "project";
      fs::create_directories(m_root);

      m_flow = std::make_unique<DropFlow>(DropFlow::Actions{
        .openProject = [this](const fs::path& project) { m_opened.push_back(project); },
        .blockWrites = [this] {
          m_blockAsked += m_blocked ? 1 : 0;
          return m_blocked;
        },
        .projectRoot = [this] { return m_root; },
        .publish = [this](const ImportedFile& file) { m_published.push_back(file.path); },
        .recorded = [this](const std::string& path) {
          std::vector<std::string> found;
          for (const auto& record : m_records)
          {
            if (record == path || record.rfind(path + "/", 0) == 0)
            {
              found.push_back(record);
            }
          }
          return found;
        }
      });
    }

    void TearDown() override
    {
      std::error_code error;
      fs::remove_all(m_dir, error);
    }

    // Writes a file and hands back its path as a drop reports it.
    std::string write(const std::string& name, const std::string& content = "x") const
    {
      const auto path = m_dir / pathFromUtf8(name.c_str());
      fs::create_directories(path.parent_path());
      std::ofstream(path, std::ios::binary) << content;
      return pathToUtf8(path);
    }

    void drop(const Paths& paths, const bool editable = true, const bool modalOpen = false) const
    {
      static_cast<void>(m_flow->receive(paths, editable, modalOpen));
    }

    fs::path m_dir;
    fs::path m_root;
    std::unique_ptr<DropFlow> m_flow;
    std::vector<fs::path> m_opened;
    Paths m_published;
    Paths m_records;
    bool m_blocked = false;
    int m_blockAsked = 0;
  };
}

TEST_F(DropFlowTest, AProjectAloneIsOpened)
{
  const auto ecs3d = write("a/game.ECS3D");
  const auto legacy = write("b/old.json", R"({"assets":{}})");
  write("c/project.ecs3d");

  for (const auto& path : { ecs3d, legacy, pathToUtf8(m_dir / "c") })
  {
    drop({ path });
    EXPECT_FALSE(m_flow->isShowing()) << path;
  }

  EXPECT_EQ(m_opened.size(), 3u);
}

TEST_F(DropFlowTest, WhatIsNotAProjectOrAnImportIsOnlyReported)
{
  fs::create_directories(m_dir / "empty");

  drop({ write("data.json", "{}"), write("notes.txt"), pathToUtf8(m_dir / "empty"), write("one.ecs3d"),
         write("two.ecs3d") });

  EXPECT_TRUE(m_opened.empty());
  EXPECT_TRUE(m_flow->isShowing());
  EXPECT_FALSE(m_flow->canImport());
  ASSERT_EQ(m_flow->unused().size(), 5u);
  EXPECT_EQ(m_flow->unused()[4].reason, "only one project can be opened at a time");
  EXPECT_TRUE(fs::is_empty(m_root));
}

TEST_F(DropFlowTest, ModelsBringTheirFilesAndTexturesImportTogether)
{
  write("m/scene.bin");
  const Paths paths = { write("m/rock.gltf", R"({"asset":{},"buffers":[{"uri":"scene.bin"}],)"
                                             R"("images":[{"uri":"skin.PNG"}]})"),
                        pathToUtf8(m_dir / "m/scene.bin"), write("m/skin.PNG"), write("wood.png"),
                        write("bad.gltf", "not json"), write("game.ecs3d") };

  drop(paths);
  ASSERT_TRUE(m_flow->canImport());
  EXPECT_EQ(m_flow->plans().size(), 3u);
  ASSERT_EQ(m_flow->unused().size(), 1u);
  EXPECT_EQ(m_flow->unused()[0].reason, "a project is only opened when dropped alone");
  EXPECT_TRUE(fs::is_empty(m_root));

  m_flow->confirm(std::nullopt, true);

  EXPECT_EQ(m_published, (Paths{ "assets/models/rock/rock.gltf", "assets/textures/wood.png" }));
  EXPECT_FALSE(m_flow->isShowing());
  EXPECT_TRUE(m_opened.empty());
}

TEST_F(DropFlowTest, TheSameNameTwiceKeepsBothEvenWhenReplacing)
{
  write("project/assets/textures/rock.png", "old");

  drop({ write("a/rock.png", "a"), write("b/Rock.png", "b") });
  m_flow->confirm(std::nullopt, true);
  EXPECT_TRUE(m_flow->isShowing());
  EXPECT_TRUE(m_published.empty());

  m_flow->confirm(ImportClashChoice::replace, true);

  ASSERT_EQ(m_published.size(), 2u);
  EXPECT_NE(m_published[0], m_published[1]);
  EXPECT_EQ(fs::file_size(m_root / pathFromUtf8(m_published[0].c_str())), 1u);
  EXPECT_EQ(fs::file_size(m_root / pathFromUtf8(m_published[1].c_str())), 1u);
}

TEST_F(DropFlowTest, AFailureDoesNotStopTheRest)
{
  const auto gone = write("gone.png");
  drop({ write("first.png"), gone, write("last.png") });
  const auto plans = m_flow->plans();
  fs::remove(m_dir / "gone.png");

  const auto outcome = importBatch::run(plans, std::nullopt);

  EXPECT_EQ(outcome.imported.size(), 2u);
  ASSERT_EQ(outcome.failures.size(), 1u);
  EXPECT_EQ(outcome.failures[0].rfind("gone.png: ", 0), 0u);
}

TEST_F(DropFlowTest, ABlockedProjectTakesNoImportButStillOpensAProject)
{
  m_blocked = true;

  drop({ write("wood.png") });

  EXPECT_EQ(m_blockAsked, 1);
  EXPECT_FALSE(m_flow->isShowing());
  EXPECT_TRUE(fs::is_empty(m_root));

  drop({ write("game.ecs3d") });
  EXPECT_EQ(m_opened.size(), 1u);
}

TEST_F(DropFlowTest, AReadOnlyServerGetsAMessageAndAnOpenDialogRefusesTheDrop)
{
  const Paths paths = { write("game.ecs3d") };

  EXPECT_TRUE(m_flow->receive(paths, true, true).has_value());
  EXPECT_FALSE(m_flow->isShowing());

  drop(paths, false);
  EXPECT_EQ(m_flow->message(), DropFlow::readOnlyMessage);
  EXPECT_TRUE(m_opened.empty());

  // Its own dialog counts as an open one; once dismissed the drop goes through.
  EXPECT_TRUE(m_flow->receive(paths, true, false).has_value());
  m_flow->dismiss();
  drop(paths);
  EXPECT_EQ(m_opened.size(), 1u);
}

TEST_F(DropFlowTest, ARecordedPathWithoutAFileIsAskedAbout)
{
  m_records = { "assets/textures/wood.png" };

  drop({ write("wood.png") });
  m_flow->confirm(std::nullopt, true);
  EXPECT_TRUE(m_flow->isShowing());
  EXPECT_TRUE(m_published.empty());

  m_flow->confirm(ImportClashChoice::keepBoth, true);
  EXPECT_EQ(m_published, (Paths{ "assets/textures/wood-1.png" }));
}

TEST_F(DropFlowTest, ReplaceKeepsBothForAModelFolderHoldingWhatTheImportWouldNotWrite)
{
  write("project/assets/models/rock/rock.gltf", "old");
  write("project/assets/models/rock/old.bin", "old");
  write("m/scene.bin");

  drop({ write("m/rock.gltf", R"({"asset":{},"buffers":[{"uri":"scene.bin"}]})"), write("wood.png") });
  ASSERT_EQ(m_flow->plans().size(), 2u);
  EXPECT_FALSE(m_flow->plans()[0].replaceable);

  m_flow->confirm(ImportClashChoice::replace, true);

  EXPECT_EQ(m_published, (Paths{ "assets/models/rock-1/rock-1.gltf", "assets/textures/wood.png" }));
  EXPECT_TRUE(fs::exists(m_root / "assets/models/rock/old.bin"));
}

TEST_F(DropFlowTest, TwoModelsTakingOneFolderDoNotOverwriteEachOther)
{
  write("a/a.bin");
  write("b/b.bin");

  drop({ write("a/rock.gltf", R"({"asset":{},"buffers":[{"uri":"a.bin"}]})"),
         write("b/rock.gltf", R"({"asset":{},"buffers":[{"uri":"b.bin"}]})") });
  m_flow->confirm(std::nullopt, true);

  EXPECT_EQ(m_published, (Paths{ "assets/models/rock/rock.gltf", "assets/models/rock-1/rock-1.gltf" }));
  EXPECT_TRUE(fs::exists(m_root / "assets/models/rock/a.bin"));
  EXPECT_TRUE(fs::exists(m_root / "assets/models/rock-1/b.bin"));
}

TEST_F(DropFlowTest, AFileThatCannotBePlannedOnConfirmIsReported)
{
  drop({ write("first.png"), write("gone.png") });
  fs::remove(m_dir / "gone.png");

  m_flow->confirm(std::nullopt, true);

  EXPECT_EQ(m_published.size(), 1u);
  EXPECT_NE(m_flow->message().find("gone.png: "), std::string::npos);
}

TEST_F(DropFlowTest, ANameOutsideTheAnsiCodePageIsReported)
{
  ASSERT_NO_THROW(drop({ write("notes.\xE3\x83\xA1\xE3\x83\xA2") }));

  EXPECT_EQ(m_flow->unused().size(), 1u);
}

TEST_F(DropFlowTest, ATextureLeftToAModelThatFailsIsReported)
{
  write("project/assets/models", "a file where the folder goes");

  drop({ write("m/rock.gltf", R"({"asset":{},"images":[{"uri":"skin.png"}]})"), write("m/skin.png") });
  m_flow->confirm(std::nullopt, true);

  EXPECT_TRUE(m_published.empty());
  EXPECT_NE(m_flow->message().find("skin.png: "), std::string::npos);
}

TEST_F(DropFlowTest, AClashTheDialogDidNotShowIsAskedAbout)
{
  write("project/assets/textures/wood.png", "old");
  drop({ write("wood.png"), write("stone.png") });
  write("project/assets/textures/stone.png", "old");

  m_flow->confirm(ImportClashChoice::replace, true);
  EXPECT_TRUE(m_flow->isShowing());
  EXPECT_TRUE(m_published.empty());

  m_flow->confirm(ImportClashChoice::replace, true);
  EXPECT_EQ(m_published, (Paths{ "assets/textures/wood.png", "assets/textures/stone.png" }));
}

TEST_F(DropFlowTest, ReplaceIsAskedAgainForWhatCannotBeReplaced)
{
  AssetImportPlan plan;
  plan.clash = true;
  plan.replaceable = false;

  EXPECT_TRUE(importBatch::mustAsk(plan, ImportClashChoice::replace));
  EXPECT_FALSE(importBatch::mustAsk(plan, ImportClashChoice::keepBoth));
}

TEST_F(DropFlowTest, SoundsImportWhateverTheirCaseAndOggIsUnused)
{
  drop({ write("jump.wav"), write("music.MP3"), write("wind.FlAc"), write("chime.ogg") });

  ASSERT_EQ(m_flow->plans().size(), 3u);
  for (const auto& plan : m_flow->plans())
  {
    EXPECT_EQ(plan.kind, ImportKind::audio);
  }
  ASSERT_EQ(m_flow->unused().size(), 1u);
  EXPECT_EQ(m_flow->unused()[0].file.filename(), "chime.ogg");
  EXPECT_EQ(m_flow->unused()[0].reason, "not a model, texture, sound or project");

  m_flow->confirm(std::nullopt, true);

  EXPECT_EQ(m_published, (Paths{ "assets/audio/jump.wav", "assets/audio/music.MP3", "assets/audio/wind.FlAc" }));
}

TEST(DroppedFiles, TheAudioPickerFilterListsTheImportedSoundExtensions)
{
  EXPECT_EQ(droppedFiles::audioPickerFilter(), "wav,flac,mp3");
}
