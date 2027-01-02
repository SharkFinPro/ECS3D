#include <gtest/gtest.h>

#include <components/ScriptFieldList.h>
#include <nlohmann/json.hpp>

#include <vector>

namespace {
  using nlohmann::json;
  using Kind = ScriptListAction::Kind;

  const json ints = { { "type", "int" } };

  TEST(ScriptFieldList, AddCopiesTheLastElementElseTakesTheDefault)
  {
    json list = json::array();

    EXPECT_TRUE(applyScriptListAction(list, ints, { Kind::add }));
    list[0] = 5;
    EXPECT_TRUE(applyScriptListAction(list, ints, { Kind::add }));

    EXPECT_EQ(list, json({ 5, 5 }));

    json full = json(std::vector<int>(maxScriptListElements, 1));
    EXPECT_FALSE(applyScriptListAction(full, ints, { Kind::add }));
    EXPECT_EQ(full.size(), maxScriptListElements);
  }

  TEST(ScriptFieldList, AddPutsZeroWhereTheCopiedElementIsNotFinite)
  {
    const nlohmann::json element = { { "type", "struct" } };
    const nlohmann::json last = { { "size", nullptr }, { "at", { nullptr, 2.0 } }, { "name", "a" } };
    // Braces around one value would copy it instead of making an array.
    auto list = nlohmann::json::array({ last });

    ASSERT_TRUE(applyScriptListAction(list, element, { ScriptListAction::Kind::add }));

    EXPECT_EQ(list.at(0), last);
    EXPECT_EQ(list.at(1), (nlohmann::json{ { "size", 0.0 }, { "at", { 0.0, 2.0 } }, { "name", "a" } }));
  }

  TEST(ScriptFieldList, AddPutsTheNearestBoundOfARangeWhereTheCopiedElementIsNotFinite)
  {
    const nlohmann::json ranged = { { "type", "float" }, { "min", 5.0 }, { "max", 10.0 } };
    auto floats = nlohmann::json::array({ nullptr });

    ASSERT_TRUE(applyScriptListAction(floats, ranged, { ScriptListAction::Kind::add }));

    EXPECT_EQ(floats, (nlohmann::json{ nullptr, 5.0 }));

    const nlohmann::json element = {
      { "type", "struct" },
      { "fields", { { { "name", "low" }, { "type", "float" }, { "min", -10.0 }, { "max", -2.0 } },
                    { { "name", "free" }, { "type", "float" } } } }
    };
    auto structs = nlohmann::json::array({ nlohmann::json{ { "low", nullptr }, { "free", nullptr } } });

    ASSERT_TRUE(applyScriptListAction(structs, element, { ScriptListAction::Kind::add }));

    EXPECT_EQ(structs.at(1), (nlohmann::json{ { "low", -2.0 }, { "free", 0.0 } }));
  }

  TEST(ScriptFieldList, RemovesAndMovesAnElementAndStopsAtTheEnds)
  {
    json list = { 1, 2, 3 };

    EXPECT_TRUE(applyScriptListAction(list, ints, { Kind::moveUp, 2 }));
    EXPECT_EQ(list, json({ 1, 3, 2 }));
    EXPECT_TRUE(applyScriptListAction(list, ints, { Kind::moveDown, 0 }));
    EXPECT_EQ(list, json({ 3, 1, 2 }));
    EXPECT_TRUE(applyScriptListAction(list, ints, { Kind::remove, 1 }));
    EXPECT_EQ(list, json({ 3, 2 }));

    EXPECT_FALSE(applyScriptListAction(list, ints, { Kind::moveUp, 0 }));
    EXPECT_FALSE(applyScriptListAction(list, ints, { Kind::moveDown, 1 }));
    EXPECT_FALSE(applyScriptListAction(list, ints, { Kind::remove, 2 }));
    EXPECT_EQ(list, json({ 3, 2 }));
  }
}
