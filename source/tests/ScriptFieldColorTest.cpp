#include <components/ScriptFieldColor.h>
#include <gtest/gtest.h>
#include <nlohmann/json.hpp>

namespace {
  using nlohmann::json;

  json colorField(const json& type, const json& color)
  {
    return { { "name", "m_a" }, { "type", type }, { "color", color } };
  }

  TEST(ScriptFieldColor, AVector3MarkedAsAColorIsOne)
  {
    EXPECT_TRUE(scriptFieldIsColor(colorField("vector3", true)));
  }

  TEST(ScriptFieldColor, AFieldWithoutAUsableColorMarkIsNotOne)
  {
    EXPECT_FALSE(scriptFieldIsColor(colorField("vector3", false)));
    EXPECT_FALSE(scriptFieldIsColor(colorField("vector3", "true")));
    EXPECT_FALSE(scriptFieldIsColor(colorField("vector3", 1)));
    EXPECT_FALSE(scriptFieldIsColor(colorField("float", true)));
    EXPECT_FALSE(scriptFieldIsColor(colorField(3, true)));
    EXPECT_FALSE(scriptFieldIsColor({ { "name", "m_a" }, { "type", "vector3" } }));
    EXPECT_FALSE(scriptFieldIsColor({ { "name", "m_a" }, { "color", true } }));
    EXPECT_FALSE(scriptFieldIsColor(json::array()));
  }
}
