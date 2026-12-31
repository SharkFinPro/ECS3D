#include <gtest/gtest.h>

#include <ClipboardText.h>
#include <EditBroadcast.h>
#include <nlohmann/json.hpp>

#include <cstddef>
#include <string>
#include <utility>

namespace {
  void expectRefused(const std::string& text, const std::string& mentioned)
  {
    const auto parsed = clipboardText::parse(text, "component");

    EXPECT_FALSE(parsed.content.has_value()) << text.substr(0, 80);
    EXPECT_NE(parsed.error.find(mentioned), std::string::npos) << parsed.error;
  }
}

TEST(ClipboardText, WhatIsWrittenReadsBack)
{
  const nlohmann::json content = { { "mass", 2.5 }, { "name", "Crate" }, { "list", { 1, 2 } } };

  const auto text = clipboardText::write("component", content);
  ASSERT_TRUE(text.has_value());

  const auto parsed = clipboardText::parse(*text, "component");
  ASSERT_TRUE(parsed.content.has_value()) << parsed.error;
  EXPECT_EQ(*parsed.content, content);
  EXPECT_TRUE(parsed.error.empty());
}

TEST(ClipboardText, TheEnvelopeNamesItsKindAndVersion)
{
  const auto text = clipboardText::write("objects", nlohmann::json::array());
  ASSERT_TRUE(text.has_value());

  const nlohmann::json expected = { { "ecs3d", "objects" }, { "version", 1 }, { "content", nlohmann::json::array() } };
  EXPECT_EQ(nlohmann::json::parse(*text), expected);
}

TEST(ClipboardText, EachRefusalSaysWhy)
{
  expectRefused("", "empty");
  expectRefused(R"({"ecs3d":"objects","version":1,"content":[]})", "different kind");
  expectRefused(R"({"ecs3d":"component","version":2,"content":{}})", "newer version");
  expectRefused(std::string(replication::maxCreatedObjectBytes + 1, ' '), "32 MiB");
}

TEST(ClipboardText, ForeignTextIsNotSomethingCopiedFromTheEditor)
{
  for (const auto* text : { "hello", "{", "[1,2]", "42", "null", R"({"content":{}})",
                            R"({"ecs3d":1,"version":1,"content":{}})", R"({"ecs3d":"component","content":{}})",
                            R"({"ecs3d":"component","version":"1","content":{}})",
                            R"({"ecs3d":"component","version":1})",
                            R"({"ecs3d":"component","version":1,"content":null})" })
  {
    expectRefused(text, "not hold something copied from the editor");
  }
}

TEST(ClipboardText, DeeplyNestedTextIsRefused)
{
  // The envelope is one level itself.
  const auto nested = [](const int levels) {
    const auto depth = static_cast<std::size_t>(levels - 1);
    return R"({"ecs3d":"component","version":1,"content":)" + std::string(depth, '[') + "1" + std::string(depth, ']')
           + "}";
  };

  EXPECT_TRUE(clipboardText::parse(nested(clipboardText::maxNesting), "component").content.has_value());
  expectRefused(nested(clipboardText::maxNesting + 1), "nested too deeply");
  expectRefused(nested(100000), "nested too deeply");
}

TEST(ClipboardText, BracketsInsideStringsAreNotNesting)
{
  const std::string brackets(clipboardText::maxNesting + 1, '[');
  const nlohmann::json content = { { "quoted", "\"" + brackets }, { "slashed", "\\" }, { "after", brackets } };
  const auto text = clipboardText::write("component", content);
  ASSERT_TRUE(text.has_value());

  const auto parsed = clipboardText::parse(*text, "component");

  ASSERT_TRUE(parsed.content.has_value()) << parsed.error;
  EXPECT_EQ(*parsed.content, content);
}

TEST(ClipboardText, ATreeAtTheObjectDepthLimitParses)
{
  const nlohmann::json field = { { "name", "path" }, { "type", "vector3" }, { "value", { 0, 0, 0 } } };
  const nlohmann::json script = { { "type", "Script" }, { "fields", nlohmann::json::array({ field }) } };
  nlohmann::json object = { { "components", nlohmann::json::array({ script }) } };
  for (std::size_t depth = 0; depth < maxObjectDepth; ++depth)
  {
    nlohmann::json parent;
    parent["children"] = nlohmann::json::array({ std::move(object) });
    object = std::move(parent);
  }

  const auto text = clipboardText::write("objects", nlohmann::json::array({ object }));
  ASSERT_TRUE(text.has_value());

  const auto parsed = clipboardText::parse(*text, "objects");
  EXPECT_TRUE(parsed.content.has_value()) << parsed.error;
}

TEST(ClipboardText, ContentThatIsNotUtf8IsNotWritten)
{
  const std::string invalid = "\xff\xfe";

  EXPECT_FALSE(clipboardText::write("component", { { "name", invalid } }).has_value());
  EXPECT_TRUE(clipboardText::write("component", { { "name", "valid" } }).has_value());
}
