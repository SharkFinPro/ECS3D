#include <gtest/gtest.h>

#include <ClipboardText.h>
#include <EditBroadcast.h>
#include <nlohmann/json.hpp>

#include <string>

namespace {
  void expectRefused(const std::string& text, const std::string& mentioned)
  {
    const auto read = clipboardText::read(text, "component");

    EXPECT_FALSE(read.content.has_value()) << text.substr(0, 80);
    EXPECT_NE(read.error.find(mentioned), std::string::npos) << read.error;
  }
}

TEST(ClipboardText, WhatIsWrittenReadsBack)
{
  const nlohmann::json content = { { "mass", 2.5 }, { "name", "Crate" }, { "list", { 1, 2 } } };

  const auto text = clipboardText::write("component", content);
  ASSERT_TRUE(text.has_value());

  const auto read = clipboardText::read(*text, "component");
  ASSERT_TRUE(read.content.has_value()) << read.error;
  EXPECT_EQ(*read.content, content);
  EXPECT_TRUE(read.error.empty());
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

TEST(ClipboardText, ContentThatIsNotUtf8IsNotWritten)
{
  const std::string invalid = "\xff\xfe";

  EXPECT_FALSE(clipboardText::write("component", { { "name", invalid } }).has_value());
  EXPECT_TRUE(clipboardText::write("component", { { "name", "valid" } }).has_value());
}
