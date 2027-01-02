#include <components/ScriptFieldDescription.h>
#include <gtest/gtest.h>
#include <nlohmann/json.hpp>
#include <limits>
#include <string>
#include <vector>

namespace {
  using nlohmann::json;

  json bounds(const json& min, const json& max)
  {
    return { { "name", "m_a" }, { "min", min }, { "max", max } };
  }

  TEST(ScriptFieldDescription, ADefaultValueSuitsEachKind)
  {
    const json mode = { { "name", "mode" }, { "type", "enum" }, { "options", { "Idle", "Chase" } } };
    const json members = { mode, { { "name", "at" }, { "type", "vector3" } },
                           { { "name", "on" }, { "type", "bool" } } };

    EXPECT_EQ(scriptFieldDefault({ { "type", "struct" }, { "fields", members } }),
              (json{ { "mode", "Idle" }, { "at", { 0.0, 0.0, 0.0 } }, { "on", false } }));
    EXPECT_EQ(scriptFieldDefault({ { "type", "string" } }), "");
    EXPECT_EQ(scriptFieldDefault({ { "type", "vector2" } }), json({ 0.0, 0.0 }));
    EXPECT_EQ(scriptFieldDefault({ { "type", "float" } }), 0.0);
  }

  TEST(ScriptFieldDescription, ReadsAFloatAndAnIntRange)
  {
    const auto floats = scriptFieldRange<float>(bounds(-1.5, 2));
    ASSERT_TRUE(floats.has_value());
    EXPECT_FLOAT_EQ(floats->first, -1.5f);
    EXPECT_FLOAT_EQ(floats->second, 2.0f);

    const auto ints = scriptFieldRange<int>(bounds(0.5, 3.5));
    ASSERT_TRUE(ints.has_value());
    EXPECT_EQ(ints->first, 1);
    EXPECT_EQ(ints->second, 3);
    EXPECT_TRUE(scriptFieldRange<int>(bounds(2, 2)).has_value());
  }

  TEST(ScriptFieldDescription, ReadsTheOptionsThatAreText)
  {
    const auto options = scriptFieldOptions({ { "options", json::array({ "A", 2, "B" }) } });

    EXPECT_EQ(options, (std::vector<std::string>{ "A", "B" }));
    EXPECT_TRUE(scriptFieldOptions({ { "options", "A" } }).empty());
    EXPECT_TRUE(scriptFieldOptions(json::object()).empty());
  }

  TEST(ScriptFieldDescription, UnusableBoundsAreNoRange)
  {
    constexpr double infinity = std::numeric_limits<double>::infinity();
    for (const auto& field : { bounds("0", 1), bounds(0, true), bounds(2, 1), bounds(0, infinity),
                               bounds(std::numeric_limits<double>::quiet_NaN(), 1), bounds(0, 1e39),
                               json{ { "min", 0 } }, json{ { "max", 1 } } })
    {
      EXPECT_FALSE(scriptFieldRange<float>(field).has_value()) << field.dump();
      EXPECT_FALSE(scriptFieldRange<int>(field).has_value()) << field.dump();
    }

    // Past what a slider takes, or with no whole number between them.
    EXPECT_FALSE(scriptFieldRange<int>(bounds(0, 2000000000)).has_value());
    EXPECT_FALSE(scriptFieldRange<int>(bounds(1.2, 1.8)).has_value());
    EXPECT_TRUE(scriptFieldRange<float>(bounds(1.2, 1.8)).has_value());
  }

  TEST(ScriptFieldDescription, ReadsHiddenHeaderAndTooltip)
  {
    const json field = { { "hidden", true }, { "header", "Movement" }, { "tooltip", "Units per second" } };

    EXPECT_TRUE(scriptFieldIsHidden(field));
    EXPECT_EQ(scriptFieldText(field, "header"), "Movement");
    EXPECT_EQ(scriptFieldText(field, "tooltip"), "Units per second");

    const json wrong = { { "hidden", "true" }, { "header", 3 } };
    EXPECT_FALSE(scriptFieldIsHidden(wrong));
    EXPECT_EQ(scriptFieldText(wrong, "header"), "");
    EXPECT_EQ(scriptFieldText(wrong, "tooltip"), "");
  }
}
