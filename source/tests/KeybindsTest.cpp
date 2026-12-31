#include <gtest/gtest.h>

#include "Keybinds.h"
#include "SettingsStore.h"

#include <cstddef>
#include <filesystem>
#include <fstream>
#include <nlohmann/json.hpp>
#include <optional>
#include <string>

namespace {
  // Same temp-directory-per-test approach as SettingsStoreTest: unique per test, cleaned up after.
  class Keybinds : public testing::Test {
  protected:
    void SetUp() override
    {
      const auto* info = testing::UnitTest::GetInstance()->current_test_info();

      m_directory = std::filesystem::temp_directory_path() /
                    ("ecs3d-" + std::string(info->test_suite_name()) + "-" + std::string(info->name()));

      std::error_code error;
      std::filesystem::remove_all(m_directory, error);

      m_file = m_directory / "settings.json";
    }

    void TearDown() override
    {
      std::error_code error;
      std::filesystem::remove_all(m_directory, error);
    }

    void writeFile(const std::string& contents) const
    {
      std::filesystem::create_directories(m_directory);
      std::ofstream out(m_file, std::ios::trunc);
      out << contents;
    }

    [[nodiscard]] nlohmann::json readFile() const
    {
      std::ifstream in(m_file);
      nlohmann::json parsed;
      in >> parsed;

      return parsed;
    }

    std::filesystem::path m_directory;
    std::filesystem::path m_file;
  };
}

TEST_F(Keybinds, ParsesAndFormatsRoundTripForVariousChords)
{
  for (const char* text : { "F10", "Ctrl+S", "Ctrl+Shift+Z", "Delete", "A", "0", "F1", "F12", "Space" })
  {
    const auto chord = parseChord(text);
    ASSERT_TRUE(chord.has_value()) << text;
    EXPECT_EQ(formatChord(*chord), text) << text;
  }
}

TEST_F(Keybinds, EveryNamedKeyMapsToItsGlfwKeyCode)
{
  struct Named {
    const char* name;
    int key;
  };

  // GLFW's numeric key codes, written out independently of the table under test.
  const Named expected[] = {
    { "A", 65 }, { "B", 66 }, { "C", 67 }, { "D", 68 }, { "E", 69 }, { "F", 70 }, { "G", 71 }, { "H", 72 },
    { "I", 73 }, { "J", 74 }, { "K", 75 }, { "L", 76 }, { "M", 77 }, { "N", 78 }, { "O", 79 }, { "P", 80 },
    { "Q", 81 }, { "R", 82 }, { "S", 83 }, { "T", 84 }, { "U", 85 }, { "V", 86 }, { "W", 87 }, { "X", 88 },
    { "Y", 89 }, { "Z", 90 },
    { "0", 48 }, { "1", 49 }, { "2", 50 }, { "3", 51 }, { "4", 52 },
    { "5", 53 }, { "6", 54 }, { "7", 55 }, { "8", 56 }, { "9", 57 },
    { "F1", 290 }, { "F2", 291 }, { "F3", 292 }, { "F4", 293 }, { "F5", 294 }, { "F6", 295 },
    { "F7", 296 }, { "F8", 297 }, { "F9", 298 }, { "F10", 299 }, { "F11", 300 }, { "F12", 301 },
    { "Escape", 256 }, { "Enter", 257 }, { "Tab", 258 }, { "Backspace", 259 }, { "Insert", 260 },
    { "Delete", 261 }, { "Right", 262 }, { "Left", 263 }, { "Down", 264 }, { "Up", 265 },
    { "PageUp", 266 }, { "PageDown", 267 }, { "Home", 268 }, { "End", 269 }, { "Space", 32 }
  };

  for (const auto& [name, key] : expected)
  {
    EXPECT_EQ(parseChord(name), (KeyChord{ key, 0 })) << name;
    EXPECT_EQ(formatChord(KeyChord{ key, 0 }), name) << name;
  }
}

TEST_F(Keybinds, EachModifierMapsToItsGlfwBit)
{
  EXPECT_EQ(parseChord("Shift+A"), (KeyChord{ 65, 0x1 }));
  EXPECT_EQ(parseChord("Ctrl+A"), (KeyChord{ 65, 0x2 }));
  EXPECT_EQ(parseChord("Alt+A"), (KeyChord{ 65, 0x4 }));
  EXPECT_EQ(parseChord("Super+A"), (KeyChord{ 65, 0x8 }));
  EXPECT_EQ(parseChord("Ctrl+Shift+Alt+Super+A"), (KeyChord{ 65, 0xF }));

  EXPECT_EQ(formatChord(KeyChord{ 65, 0x1 }), "Shift+A");
  EXPECT_EQ(formatChord(KeyChord{ 65, 0x2 }), "Ctrl+A");
  EXPECT_EQ(formatChord(KeyChord{ 65, 0x4 }), "Alt+A");
  EXPECT_EQ(formatChord(KeyChord{ 65, 0x8 }), "Super+A");
  EXPECT_EQ(formatChord(KeyChord{ 65, 0xF }), "Ctrl+Shift+Alt+Super+A");
}

TEST_F(Keybinds, ParsingIsCaseInsensitiveButFormattingIsCanonical)
{
  const auto lower = parseChord("ctrl+shift+z");
  const auto mixed = parseChord("cTrL+ShIfT+z");

  ASSERT_TRUE(lower.has_value());
  ASSERT_TRUE(mixed.has_value());

  EXPECT_EQ(*lower, *mixed);
  EXPECT_EQ(formatChord(*lower), "Ctrl+Shift+Z");
}

TEST_F(Keybinds, ModifierOrderInTheInputDoesNotAffectTheParsedChord)
{
  // Shift+Ctrl+S and Ctrl+Shift+S mean the same chord; the canonical spelling always sorts them
  // Ctrl+Shift+Alt+Super.
  const auto reordered = parseChord("Shift+Ctrl+S");
  ASSERT_TRUE(reordered.has_value());

  EXPECT_EQ(formatChord(*reordered), "Ctrl+Shift+S");
}

TEST_F(Keybinds, RejectsAModifierWithNoKey)
{
  EXPECT_FALSE(parseChord("Ctrl").has_value());
  EXPECT_FALSE(parseChord("Ctrl+").has_value());
  EXPECT_FALSE(parseChord("Ctrl+Shift").has_value());
}

TEST_F(Keybinds, RejectsGarbageAndEmptyStrings)
{
  EXPECT_FALSE(parseChord("").has_value());
  EXPECT_FALSE(parseChord("NotAKey").has_value());
  EXPECT_FALSE(parseChord("Ctrl+NotAKey").has_value());
  EXPECT_FALSE(parseChord("Xyz+S").has_value());
}

TEST_F(Keybinds, DefaultTableMatchesTheSpecCatalogue)
{
  const KeybindTable table;

  EXPECT_EQ(formatChord(*table.binding(EditorAction::toggleGui)), "F10");
  EXPECT_EQ(formatChord(*table.binding(EditorAction::saveProject)), "Ctrl+S");
  EXPECT_EQ(formatChord(*table.binding(EditorAction::saveProjectAs)), "Ctrl+Shift+S");
  EXPECT_EQ(formatChord(*table.binding(EditorAction::undo)), "Ctrl+Z");
  EXPECT_EQ(formatChord(*table.binding(EditorAction::redo)), "Ctrl+Shift+Z");
  EXPECT_EQ(formatChord(*table.binding(EditorAction::deleteSelection)), "Delete");
  EXPECT_EQ(formatChord(*table.binding(EditorAction::duplicateSelection)), "Ctrl+D");
  EXPECT_EQ(formatChord(*table.binding(EditorAction::cutSelection)), "Ctrl+X");
  EXPECT_EQ(formatChord(*table.binding(EditorAction::copySelection)), "Ctrl+C");
  EXPECT_EQ(formatChord(*table.binding(EditorAction::pasteClipboard)), "Ctrl+V");
  EXPECT_EQ(formatChord(*table.binding(EditorAction::focusSelection)), "F");

  // 1/2/3 rather than W/E/R, which the free-fly camera's WASD movement already claims.
  EXPECT_EQ(formatChord(*table.binding(EditorAction::gizmoTranslate)), "1");
  EXPECT_EQ(formatChord(*table.binding(EditorAction::gizmoRotate)), "2");
  EXPECT_EQ(formatChord(*table.binding(EditorAction::gizmoScale)), "3");
}

TEST_F(Keybinds, ToggleProfilerDefaultsToF3AndNoOtherActionDoes)
{
  const KeybindTable table;

  EXPECT_EQ(formatChord(*table.binding(EditorAction::toggleProfiler)), "F3");
  EXPECT_EQ(table.actionFor(*parseChord("F3")), EditorAction::toggleProfiler);

  int holders = 0;
  for (const auto& info : editorActions())
  {
    if (info.defaultChord == parseChord("F3"))
    {
      ++holders;
    }
  }

  EXPECT_EQ(holders, 1);
}

TEST_F(Keybinds, AssignRefusesAChordAlreadyHeldByAnotherAction)
{
  SettingsStore settings(m_file);
  KeybindTable table;
  table.load(settings);

  const auto saveChord = *table.binding(EditorAction::saveProject);

  const auto outcome = table.assign(EditorAction::focusSelection, saveChord, settings);

  EXPECT_EQ(outcome.result, KeybindTable::AssignResult::refused);
  ASSERT_TRUE(outcome.heldBy.has_value());
  EXPECT_EQ(*outcome.heldBy, EditorAction::saveProject);

  // Neither action's binding moved: the refusal must not have half-applied.
  EXPECT_EQ(table.binding(EditorAction::focusSelection), parseChord("F"));
  EXPECT_EQ(table.binding(EditorAction::saveProject), saveChord);

  EXPECT_FALSE(settings.hasPendingWrite());
  EXPECT_EQ(settings.get<std::string>("keybinds.focusSelection", "absent"), "absent");
}

TEST_F(Keybinds, AssigningAnActionItsCurrentChordSucceeds)
{
  SettingsStore settings(m_file);
  KeybindTable table;
  table.load(settings);

  const auto outcome = table.assign(EditorAction::saveProject, *parseChord("Ctrl+S"), settings);

  EXPECT_EQ(outcome.result, KeybindTable::AssignResult::assigned);
  EXPECT_FALSE(outcome.heldBy.has_value());
  EXPECT_EQ(table.binding(EditorAction::saveProject), parseChord("Ctrl+S"));
}

TEST_F(Keybinds, ResettingAnActionAlreadyAtItsDefaultSucceeds)
{
  SettingsStore settings(m_file);
  KeybindTable table;
  table.load(settings);

  const auto outcome = table.reset(EditorAction::saveProject, settings);

  EXPECT_EQ(outcome.result, KeybindTable::AssignResult::assigned);
  EXPECT_FALSE(outcome.heldBy.has_value());
  EXPECT_EQ(table.binding(EditorAction::saveProject), parseChord("Ctrl+S"));
}

TEST_F(Keybinds, PositiveControlAssigningAFreeChordSucceeds)
{
  // The control for the refusal test above: a chord nothing holds does assign, proving assign() isn't
  // just always refusing.
  SettingsStore settings(m_file);
  KeybindTable table;
  table.load(settings);

  const auto freeChord = *parseChord("Ctrl+Alt+K");

  const auto outcome = table.assign(EditorAction::focusSelection, freeChord, settings);

  EXPECT_EQ(outcome.result, KeybindTable::AssignResult::assigned);
  EXPECT_FALSE(outcome.heldBy.has_value());
  EXPECT_EQ(table.binding(EditorAction::focusSelection), freeChord);
}

TEST_F(Keybinds, UnbindingFreesAChordForAnotherAction)
{
  SettingsStore settings(m_file);
  KeybindTable table;
  table.load(settings);

  const auto saveChord = *table.binding(EditorAction::saveProject);

  // Before freeing it, the chord is still held - the same refusal machinery as above.
  ASSERT_EQ(table.assign(EditorAction::focusSelection, saveChord, settings).result,
           KeybindTable::AssignResult::refused);

  table.unbind(EditorAction::saveProject, settings);
  EXPECT_FALSE(table.binding(EditorAction::saveProject).has_value());

  const auto outcome = table.assign(EditorAction::focusSelection, saveChord, settings);
  EXPECT_EQ(outcome.result, KeybindTable::AssignResult::assigned);
  EXPECT_EQ(table.binding(EditorAction::focusSelection), saveChord);
}

TEST_F(Keybinds, ResetClearsTheStoredKeyAndReturnsToTheDefault)
{
  SettingsStore settings(m_file);
  KeybindTable table;
  table.load(settings);

  table.assign(EditorAction::focusSelection, *parseChord("Ctrl+Alt+K"), settings);
  settings.flush();
  ASSERT_TRUE(readFile().contains("keybinds.focusSelection"));

  table.reset(EditorAction::focusSelection, settings);
  settings.flush();

  EXPECT_FALSE(readFile().contains("keybinds.focusSelection"));
  EXPECT_EQ(table.binding(EditorAction::focusSelection), parseChord("F"));
}

TEST_F(Keybinds, ResetRefusesWhenTheDefaultIsHeldByAnotherAction)
{
  // Repro for the reset bijection break: free saveProject's default chord, hand it to another action,
  // then reset saveProject - it must not silently displace the new holder.
  SettingsStore settings(m_file);
  KeybindTable table;
  table.load(settings);

  table.unbind(EditorAction::saveProject, settings);
  ASSERT_EQ(table.assign(EditorAction::duplicateSelection, *parseChord("Ctrl+S"), settings).result,
           KeybindTable::AssignResult::assigned);

  static const std::string absentMarker = "\x01__absent__";
  const auto storeValueBefore = settings.get<std::string>("keybinds.saveProject", absentMarker);

  const auto outcome = table.reset(EditorAction::saveProject, settings);

  EXPECT_EQ(outcome.result, KeybindTable::AssignResult::refused);
  ASSERT_TRUE(outcome.heldBy.has_value());
  EXPECT_EQ(*outcome.heldBy, EditorAction::duplicateSelection);

  // Neither binding moved, and the store entry for saveProject is exactly what it was before reset() ran.
  EXPECT_FALSE(table.binding(EditorAction::saveProject).has_value());
  EXPECT_EQ(table.binding(EditorAction::duplicateSelection), parseChord("Ctrl+S"));
  EXPECT_EQ(settings.get<std::string>("keybinds.saveProject", absentMarker), storeValueBefore);
}

TEST_F(Keybinds, PositiveControlResetSucceedsOnceTheHolderIsUnbound)
{
  // The control for the refusal above: once the chord is free again, reset() does restore the default.
  SettingsStore settings(m_file);
  KeybindTable table;
  table.load(settings);

  table.unbind(EditorAction::saveProject, settings);
  ASSERT_EQ(table.assign(EditorAction::duplicateSelection, *parseChord("Ctrl+S"), settings).result,
           KeybindTable::AssignResult::assigned);

  table.unbind(EditorAction::duplicateSelection, settings);

  const auto outcome = table.reset(EditorAction::saveProject, settings);

  EXPECT_EQ(outcome.result, KeybindTable::AssignResult::assigned);
  EXPECT_FALSE(outcome.heldBy.has_value());
  EXPECT_EQ(table.binding(EditorAction::saveProject), parseChord("Ctrl+S"));
}

TEST_F(Keybinds, ResetRestoresTheDefaultAfterUnbinding)
{
  // Unbind (rather than reassign) an action with a real, bound default, then reset it - the plain path
  // reset() is for, and the positive control for the gizmo-action version below.
  SettingsStore settings(m_file);
  KeybindTable table;
  table.load(settings);

  table.unbind(EditorAction::focusSelection, settings);
  ASSERT_FALSE(table.binding(EditorAction::focusSelection).has_value());

  const auto outcome = table.reset(EditorAction::focusSelection, settings);

  EXPECT_EQ(outcome.result, KeybindTable::AssignResult::assigned);
  EXPECT_FALSE(outcome.heldBy.has_value());
  EXPECT_EQ(table.binding(EditorAction::focusSelection), parseChord("F"));
}

TEST_F(Keybinds, ResetRestoresAGizmoActionsDefaultChord)
{
  // The gizmo actions ship with real defaults (1/2/3), so resetting one after unbinding it follows the
  // same path as any other action's default.
  SettingsStore settings(m_file);
  KeybindTable table;
  table.load(settings);

  table.unbind(EditorAction::gizmoRotate, settings);
  ASSERT_FALSE(table.binding(EditorAction::gizmoRotate).has_value());

  const auto outcome = table.reset(EditorAction::gizmoRotate, settings);

  EXPECT_EQ(outcome.result, KeybindTable::AssignResult::assigned);
  EXPECT_FALSE(outcome.heldBy.has_value());
  EXPECT_EQ(formatChord(*table.binding(EditorAction::gizmoRotate)), "2");
}

TEST_F(Keybinds, ResetAllClearsEveryStoredKeyAndRestoresAllDefaults)
{
  SettingsStore settings(m_file);
  KeybindTable table;
  table.load(settings);

  table.assign(EditorAction::focusSelection, *parseChord("Ctrl+Alt+K"), settings);
  table.unbind(EditorAction::toggleGui, settings);
  settings.flush();

  table.resetAll(settings);
  settings.flush();

  const auto written = readFile();
  for (const auto& info : editorActions())
  {
    EXPECT_FALSE(written.contains(std::string("keybinds.") + info.id)) << info.id;
    EXPECT_EQ(table.binding(info.action), info.defaultChord) << info.id;
  }
}

TEST_F(Keybinds, ABindingSurvivesAFreshTableOverTheSameFile)
{
  {
    SettingsStore settings(m_file);
    KeybindTable table;
    table.load(settings);

    table.assign(EditorAction::focusSelection, *parseChord("Ctrl+Alt+K"), settings);
    table.unbind(EditorAction::toggleGui, settings);
    settings.flush();
  }

  const SettingsStore reloadedSettings(m_file);
  KeybindTable reloadedTable;
  reloadedTable.load(reloadedSettings);

  EXPECT_EQ(reloadedTable.binding(EditorAction::focusSelection), parseChord("Ctrl+Alt+K"));
  EXPECT_FALSE(reloadedTable.binding(EditorAction::toggleGui).has_value());

  // Untouched actions still follow their defaults.
  EXPECT_EQ(reloadedTable.binding(EditorAction::saveProject), parseChord("Ctrl+S"));
}

TEST_F(Keybinds, AHandEditedDuplicateResolvesToAValidBijectionOnLoad)
{
  // Both actions written to the same chord by hand: the store-sourced values tie, so declaration order
  // (toggleGui before saveProject) decides, and the loser is left unbound rather than the table holding
  // two actions on one chord.
  writeFile(R"({"keybinds.toggleGui": "Ctrl+S", "keybinds.saveProject": "Ctrl+S"})");

  const SettingsStore settings(m_file);
  KeybindTable table;
  table.load(settings);

  EXPECT_EQ(table.binding(EditorAction::toggleGui), parseChord("Ctrl+S"));
  EXPECT_FALSE(table.binding(EditorAction::saveProject).has_value());

  // The table stays a bijection: no two actions share a chord.
  for (const auto& a : editorActions())
  {
    for (const auto& b : editorActions())
    {
      if (a.action == b.action)
      {
        continue;
      }

      const auto chordA = table.binding(a.action);
      const auto chordB = table.binding(b.action);
      if (chordA.has_value() && chordB.has_value())
      {
        EXPECT_NE(*chordA, *chordB) << a.id << " vs " << b.id;
      }
    }
  }
}

TEST_F(Keybinds, AStoredChordBeatsAnotherActionsDefaultOnTheSameChord)
{
  // saveProject comes first in the catalogue and defaults to Ctrl+S, but only focusSelection's value was
  // actually written, so it wins and the default holder is left unbound.
  writeFile(R"({"keybinds.focusSelection": "Ctrl+S"})");

  const SettingsStore settings(m_file);
  KeybindTable table;
  table.load(settings);

  EXPECT_EQ(table.binding(EditorAction::focusSelection), parseChord("Ctrl+S"));
  EXPECT_FALSE(table.binding(EditorAction::saveProject).has_value());
  EXPECT_EQ(table.actionFor(*parseChord("Ctrl+S")), EditorAction::focusSelection);

  // Positive control: an action whose default nothing contests keeps it.
  EXPECT_EQ(table.binding(EditorAction::undo), parseChord("Ctrl+Z"));
}

TEST_F(Keybinds, AHandEditedGarbageValueFallsBackToTheDefault)
{
  writeFile(R"({"keybinds.saveProject": "not a real chord"})");

  const SettingsStore settings(m_file);
  KeybindTable table;
  table.load(settings);

  EXPECT_EQ(table.binding(EditorAction::saveProject), parseChord("Ctrl+S"));
}

TEST_F(Keybinds, KeyCodeFallbackRejectsAnOverflowingNumberInsteadOfThrowing)
{
  EXPECT_FALSE(parseChord("Key99999999999999").has_value());
}

TEST_F(Keybinds, KeyCodeFallbackRejectsTrailingJunkAfterTheDigits)
{
  EXPECT_FALSE(parseChord("Key12x").has_value());
}

TEST_F(Keybinds, KeyCodeFallbackRejectsAnEmptyNumber)
{
  EXPECT_FALSE(parseChord("Key").has_value());
}

TEST_F(Keybinds, KeyCodeFallbackRejectsANegativeNumber)
{
  EXPECT_FALSE(parseChord("Key-1").has_value());
}

TEST_F(Keybinds, PositiveControlKeyCodeFallbackRoundTripsAValidCode)
{
  // The control for the four rejections above: a well-formed "Key<code>" still parses.
  const auto chord = parseChord("Key65");

  ASSERT_TRUE(chord.has_value());
  EXPECT_EQ(chord->key, 65);
}

TEST_F(Keybinds, AKeyOutsideTheNamedSetFormatsAsItsCode)
{
  EXPECT_EQ(formatChord(KeyChord{ 96, 0 }), "Key96");
  EXPECT_EQ(formatChord(KeyChord{ 96, 0x2 }), "Ctrl+Key96");
  EXPECT_EQ(parseChord("Key96"), (KeyChord{ 96, 0 }));
  EXPECT_EQ(parseChord("Ctrl+Key96"), (KeyChord{ 96, 0x2 }));
}

TEST_F(Keybinds, AKeyCodeOfZeroIsAValidFallbackChord)
{
  EXPECT_EQ(parseChord("Key0"), (KeyChord{ 0, 0 }));
  EXPECT_EQ(formatChord(KeyChord{ 0, 0 }), "Key0");
}

TEST_F(Keybinds, ANegativeKeyFormatsAsEmpty)
{
  EXPECT_TRUE(formatChord(KeyChord{ -1, 0 }).empty());
}

TEST_F(Keybinds, LoadFallsBackToTheDefaultWhenAStoredKeyCodeOverflows)
{
  writeFile(R"({"keybinds.saveProject": "Key99999999999999"})");

  const SettingsStore settings(m_file);
  KeybindTable table;
  table.load(settings);

  EXPECT_EQ(table.binding(EditorAction::saveProject), parseChord("Ctrl+S"));
}

TEST_F(Keybinds, TerrainActionsAppendAfterTheProfilerWithTheirIdsLabelsAndChords)
{
  struct Expected {
    EditorAction action;
    const char* id;
    const char* label;
    const char* chord;
  };

  const Expected expected[] = {
    { EditorAction::terrainMode, "terrainMode", "Terrain: Toggle Mode", "T" },
    { EditorAction::terrainAdd, "terrainAdd", "Terrain: Add", "Alt+1" },
    { EditorAction::terrainSubtract, "terrainSubtract", "Terrain: Subtract", "Alt+2" },
    { EditorAction::terrainSmooth, "terrainSmooth", "Terrain: Smooth", "Alt+3" },
    { EditorAction::terrainFlatten, "terrainFlatten", "Terrain: Flatten", "Alt+4" },
    { EditorAction::terrainPaint, "terrainPaint", "Terrain: Paint", "Alt+5" },
    { EditorAction::terrainRadiusUp, "terrainRadiusUp", "Terrain: Grow Brush", "PageUp" },
    { EditorAction::terrainRadiusDown, "terrainRadiusDown", "Terrain: Shrink Brush", "PageDown" }
  };

  std::size_t index = static_cast<std::size_t>(EditorAction::toggleProfiler) + 1;

  for (const Expected& entry : expected)
  {
    EXPECT_EQ(static_cast<std::size_t>(entry.action), index) << entry.id;

    const EditorActionInfo& info = actionInfo(entry.action);
    EXPECT_STREQ(info.id, entry.id);
    EXPECT_STREQ(info.label, entry.label);
    ASSERT_TRUE(info.defaultChord.has_value()) << entry.id;
    EXPECT_EQ(info.defaultChord, parseChord(entry.chord)) << entry.id;
    ++index;
  }

  EXPECT_EQ(index, editorActionCount);
}

TEST_F(Keybinds, LoadingAnEmptyStoreBindsEveryTerrainActionToItsDefault)
{
  const SettingsStore settings(m_file);
  KeybindTable table;
  table.load(settings);

  EXPECT_EQ(table.binding(EditorAction::terrainMode), parseChord("T"));
  EXPECT_EQ(table.binding(EditorAction::terrainAdd), parseChord("Alt+1"));
  EXPECT_EQ(table.binding(EditorAction::terrainSubtract), parseChord("Alt+2"));
  EXPECT_EQ(table.binding(EditorAction::terrainSmooth), parseChord("Alt+3"));
  EXPECT_EQ(table.binding(EditorAction::terrainFlatten), parseChord("Alt+4"));
  EXPECT_EQ(table.binding(EditorAction::terrainPaint), parseChord("Alt+5"));
  EXPECT_EQ(table.binding(EditorAction::terrainRadiusUp), parseChord("PageUp"));
  EXPECT_EQ(table.binding(EditorAction::terrainRadiusDown), parseChord("PageDown"));

  EXPECT_EQ(table.actionFor(*parseChord("Alt+1")), EditorAction::terrainAdd);
  EXPECT_EQ(table.actionFor(*parseChord("Alt+5")), EditorAction::terrainPaint);
  EXPECT_EQ(table.actionFor(*parseChord("1")), EditorAction::gizmoTranslate);
}

TEST_F(Keybinds, EveryDefaultChordIsBoundAndUniqueSoTheTableIsBijective)
{
  const KeybindTable table;

  for (const auto& a : editorActions())
  {
    ASSERT_TRUE(a.defaultChord.has_value()) << a.id;
    EXPECT_EQ(table.actionFor(*a.defaultChord), a.action) << a.id;

    for (const auto& b : editorActions())
    {
      if (a.action != b.action)
      {
        EXPECT_NE(a.defaultChord, b.defaultChord) << a.id << " vs " << b.id;
      }
    }
  }
}

TEST_F(Keybinds, AnExistingUserChordThatEqualsANewTerrainDefaultWinsAndLeavesTheTerrainActionUnbound)
{
  writeFile(R"({
    "keybinds.focusSelection": "T",
    "keybinds.duplicateSelection": "Alt+1",
    "keybinds.deleteSelection": "PageUp"
  })");

  const SettingsStore settings(m_file);
  KeybindTable table;
  table.load(settings);

  EXPECT_EQ(table.binding(EditorAction::focusSelection), parseChord("T"));
  EXPECT_EQ(table.binding(EditorAction::duplicateSelection), parseChord("Alt+1"));
  EXPECT_EQ(table.binding(EditorAction::deleteSelection), parseChord("PageUp"));
  EXPECT_FALSE(table.binding(EditorAction::terrainMode).has_value());
  EXPECT_FALSE(table.binding(EditorAction::terrainAdd).has_value());
  EXPECT_FALSE(table.binding(EditorAction::terrainRadiusUp).has_value());

  // Positive control: terrain actions whose defaults nobody claimed stay bound.
  EXPECT_EQ(table.binding(EditorAction::terrainSubtract), parseChord("Alt+2"));
  EXPECT_EQ(table.binding(EditorAction::terrainRadiusDown), parseChord("PageDown"));
}
