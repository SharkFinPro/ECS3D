#include <gtest/gtest.h>

#include "ScriptFieldEdit.h"

#include <nlohmann/json.hpp>
#include <cstdint>
#include <limits>
#include <string>

namespace {
  nlohmann::json makeField(const std::string& name, const std::string& type, const nlohmann::json& value)
  {
    return {
      { "name", name },
      { "type", type },
      { "value", value }
    };
  }

  std::string reject(const nlohmann::json& field, const std::string& cachedType)
  {
    return scripting::rejectFieldEdit(field, &cachedType);
  }

  TEST(ScriptFieldEditTest, AcceptsWellTypedValues)
  {
    EXPECT_EQ(reject(makeField("speed", "float", 1.5), "float"), "");
    EXPECT_EQ(reject(makeField("count", "int", 3), "int"), "");
    EXPECT_EQ(reject(makeField("enabled", "bool", true), "bool"), "");
    EXPECT_EQ(reject(makeField("offset", "vector3", nlohmann::json::array({ 1.0, 2, -3.5 })), "vector3"), "");
    EXPECT_EQ(reject(makeField("label", "string", "hello"), "string"), "");
  }

  TEST(ScriptFieldEditTest, ChecksTheShapeOfVectorTwoAndEnumValues)
  {
    EXPECT_EQ(reject(makeField("cell", "vector2", nlohmann::json::array({ 1, 2.5 })), "vector2"), "");
    EXPECT_EQ(reject(makeField("mode", "enum", "Chase"), "enum"), "");

    EXPECT_EQ(reject(makeField("cell", "vector2", nlohmann::json::array({ 1, 2, 3 })), "vector2"),
              "field 'cell' value does not match type vector2");
    // A part the bridge could not write as a number keeps the instance's.
    EXPECT_EQ(reject(makeField("cell", "vector2", nlohmann::json::array({ 1, nullptr })), "vector2"), "");
    EXPECT_EQ(reject(makeField("tint", "vector3", nlohmann::json::array({ nullptr, 5, 2 })), "vector3"), "");
    EXPECT_EQ(reject(makeField("tint", "vector3", nlohmann::json::array({ nullptr, "x", 2 })), "vector3"),
              "field 'tint' value does not match type vector3");
    EXPECT_EQ(reject(makeField("mode", "enum", 1), "enum"), "field 'mode' value does not match type enum");
  }

  TEST(ScriptFieldEditTest, ChecksAListAndAStructAgainstTheExposedDescription)
  {
    const auto check = [](const nlohmann::json& value, const std::string& type, const nlohmann::json& exposed) {
      const auto edit = makeField("waves", type, value);

      return scripting::rejectFieldEdit(edit, &type, &exposed);
    };
    const nlohmann::json members = nlohmann::json::array({ { { "name", "count" }, { "type", "int" } },
                                                           { { "name", "delay" }, { "type", "float" } } });
    const nlohmann::json list = { { "element", { { "type", "struct" }, { "fields", members } } } };

    EXPECT_EQ(check({ { { "count", 1 }, { "delay", 0.5 }, { "gone", "x" } }, nlohmann::json::object() },
                    "list", list), "");
    EXPECT_EQ(check({ { { "count", 1 } }, { { "count", 1.5 } } }, "list", list),
              "field 'waves[1].count' value does not match type int");
    EXPECT_EQ(check({ 4 }, "list", list), "field 'waves[0]' value does not match type struct");
    EXPECT_EQ(check(nlohmann::json::object(), "list", list), "field 'waves' value does not match type list");
    EXPECT_EQ(check({ { "delay", "soon" } }, "struct", { { "fields", members } }),
              "field 'waves.delay' value does not match type float");

    const nlohmann::json ints = { { "element", { { "type", "int" } } } };
    EXPECT_EQ(check(nlohmann::json(std::vector<int>(1024, 0)), "list", ints), "");
    EXPECT_EQ(check(nlohmann::json(std::vector<int>(1025, 0)), "list", ints),
              "field 'waves' has more than 1024 elements");
  }

  TEST(ScriptFieldEditTest, AFloatThatIsNullKeepsTheInstancesAndIsNotRefused)
  {
    EXPECT_EQ(reject(makeField("speed", "float", nullptr), "float"), "");
    EXPECT_EQ(reject(makeField("count", "int", nullptr), "int"), "field 'count' value does not match type int");
  }

  TEST(ScriptFieldEditTest, ANonFiniteMemberDoesNotRefuseTheRestOfAStruct)
  {
    const std::string type = "struct";
    const nlohmann::json exposed = { { "fields", { { { "name", "size" }, { "type", "float" } },
                                                   { { "name", "at" }, { "type", "vector2" } },
                                                   { { "name", "count" }, { "type", "int" } } } } };
    const auto check = [&type, &exposed](const nlohmann::json& value) {
      return scripting::rejectFieldEdit(makeField("spot", type, value), &type, &exposed);
    };

    EXPECT_EQ(check({ { "size", nullptr }, { "at", { nullptr, 1 } }, { "count", 2 } }), "");
    EXPECT_EQ(check({ { "at", { nullptr } } }), "field 'spot.at' value does not match type vector2");
    EXPECT_EQ(check({ { "count", nullptr } }), "field 'spot.count' value does not match type int");
  }

  TEST(ScriptFieldEditTest, AListTheInstanceDoesNotDescribeIsRefused)
  {
    const std::string type = "list";
    auto edit = makeField("waves", "list", { 1 });
    edit["element"] = { { "type", "int" } };

    EXPECT_EQ(scripting::rejectFieldEdit(edit, &type), "field 'waves' has no description of its element");
  }

  TEST(ScriptFieldEditTest, AcceptsAnIntegralNumberForFloat)
  {
    EXPECT_EQ(reject(makeField("speed", "float", 2), "float"), "");
  }

  TEST(ScriptFieldEditTest, RejectsAnIncompleteEntry)
  {
    nlohmann::json noValue = {
      { "name", "speed" },
      { "type", "float" }
    };
    EXPECT_EQ(reject(noValue, "float"), "field entry is missing name, type or value");

    nlohmann::json noName = {
      { "type", "float" },
      { "value", 1.0 }
    };
    EXPECT_EQ(reject(noName, "float"), "field entry is missing name, type or value");

    nlohmann::json noType = {
      { "name", "speed" },
      { "value", 1.0 }
    };
    EXPECT_EQ(reject(noType, "float"), "field entry is missing name, type or value");
  }

  TEST(ScriptFieldEditTest, RejectsAFieldTheScriptDoesNotExpose)
  {
    EXPECT_EQ(scripting::rejectFieldEdit(makeField("gone", "float", 1.0), nullptr),
              "field 'gone' is not exposed by the script");
  }

  TEST(ScriptFieldEditTest, RejectsATagThatDisagreesWithTheInstance)
  {
    EXPECT_EQ(reject(makeField("offset", "float", 1.0), "vector3"),
              "field 'offset' is vector3 but the edit says float");
  }

  TEST(ScriptFieldEditTest, RejectsAnUnsupportedTag)
  {
    EXPECT_EQ(reject(makeField("model", "asset", "cube.obj"), "asset"),
              "field 'model' has unsupported type asset");
  }

  TEST(ScriptFieldEditTest, RejectsAnIntegerOutsideIntsRange)
  {
    constexpr auto max = std::numeric_limits<int>::max();
    constexpr auto min = std::numeric_limits<int>::min();

    EXPECT_EQ(reject(makeField("count", "int", max), "int"), "");
    EXPECT_EQ(reject(makeField("count", "int", min), "int"), "");
    EXPECT_EQ(reject(makeField("count", "int", static_cast<std::int64_t>(max) + 1), "int"),
              "field 'count' value is out of range for int");
    EXPECT_EQ(reject(makeField("count", "int", static_cast<std::int64_t>(min) - 1), "int"),
              "field 'count' value is out of range for int");
  }

  TEST(ScriptFieldEditTest, ParsedPositiveIntegersAreCheckedAgainstIntsRange)
  {
    // json::parse stores a non-negative integer as unsigned, the form a wire edit arrives in.
    const auto parsed = [](const char* text) { return makeField("count", "int", nlohmann::json::parse(text)); };
    ASSERT_TRUE(parsed("2147483647").at("value").is_number_unsigned());

    EXPECT_EQ(reject(parsed("2147483647"), "int"), "");
    EXPECT_EQ(reject(parsed("2147483648"), "int"), "field 'count' value is out of range for int");
    EXPECT_EQ(reject(parsed("18446744073709551615"), "int"), "field 'count' value is out of range for int");
  }

  TEST(ScriptFieldEditTest, RejectsAValueOfTheWrongJsonType)
  {
    EXPECT_EQ(reject(makeField("speed", "float", "fast"), "float"), "field 'speed' value does not match type float");
    EXPECT_EQ(reject(makeField("count", "int", 1.5), "int"), "field 'count' value does not match type int");
    EXPECT_EQ(reject(makeField("enabled", "bool", 1), "bool"), "field 'enabled' value does not match type bool");
    EXPECT_EQ(reject(makeField("label", "string", 1.0), "string"), "field 'label' value does not match type string");
    EXPECT_EQ(reject(makeField("offset", "vector3", 1.0), "vector3"), "field 'offset' value does not match type vector3");
  }

  nlohmann::json renamed(const nlohmann::json& fields)
  {
    return scripting::renameFormerFields(fields, { { "velocity", { "speed", "pace" } }, { "speed2", { "velocity" } } });
  }

  TEST(ScriptFieldEditTest, AnEntryUnderAFormerNameTakesTheCurrentOne)
  {
    const auto result = renamed(nlohmann::json::array({ makeField("pace", "float", 2.0), makeField("x", "int", 1), 5 }));

    EXPECT_EQ(result, nlohmann::json::array({ makeField("velocity", "float", 2.0), makeField("x", "int", 1), 5 }));
  }

  TEST(ScriptFieldEditTest, TheCurrentNameBeatsAFormerOne)
  {
    const auto result = renamed(nlohmann::json::array(
      { makeField("speed", "float", 1.0), makeField("velocity", "float", 2.0) }));

    // "velocity" is also a former name of speed2, but a current name is never renamed.
    EXPECT_EQ(result, nlohmann::json::array({ makeField("velocity", "float", 2.0) }));
  }

  TEST(ScriptFieldEditTest, TheFirstDeclaredFormerNameWins)
  {
    const auto result = renamed(nlohmann::json::array(
      { makeField("pace", "float", 2.0), makeField("speed", "float", 1.0) }));

    EXPECT_EQ(result, nlohmann::json::array({ makeField("velocity", "float", 1.0) }));
  }

  TEST(ScriptFieldEditTest, ANameStillInUseDoesNotOutrankAnotherFieldsFormerName)
  {
    const auto result = scripting::renameFormerFields(
      nlohmann::json::array({ makeField("speed", "float", 9.0), makeField("pace", "float", 5.0) }),
      { { "speed", {} }, { "x", { "speed", "pace" } } });

    EXPECT_EQ(result, nlohmann::json::array({ makeField("speed", "float", 9.0), makeField("x", "float", 5.0) }));
  }

  TEST(ScriptFieldEditTest, AFormerNameAnEarlierFieldTakesDoesNotOutrankALaterFields)
  {
    const auto result = scripting::renameFormerFields(
      nlohmann::json::array({ makeField("a", "float", 1.0), makeField("b", "float", 2.0) }),
      { { "x", { "a" } }, { "y", { "a", "b" } } });

    EXPECT_EQ(result, nlohmann::json::array({ makeField("x", "float", 1.0), makeField("y", "float", 2.0) }));
  }

  TEST(ScriptFieldEditTest, RejectsAMisshapenVector3)
  {
    EXPECT_EQ(reject(makeField("offset", "vector3", nlohmann::json::array({ 1.0, 2.0 })), "vector3"),
              "field 'offset' value does not match type vector3");
    EXPECT_EQ(reject(makeField("offset", "vector3", nlohmann::json::array({ 1.0, 2.0, 3.0, 4.0 })), "vector3"),
              "field 'offset' value does not match type vector3");
    EXPECT_EQ(reject(makeField("offset", "vector3", nlohmann::json::array({ 1.0, "two", 3.0 })), "vector3"),
              "field 'offset' value does not match type vector3");
  }
}
