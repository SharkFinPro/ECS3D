#include <gtest/gtest.h>

#include <ProjectErrorList.h>

#include <string>
#include <vector>

TEST(ProjectErrorListTest, AssetFailuresComeFirstThenMessages)
{
  const std::vector<projectErrorList::AssetFailure> failures = { { "Model", "bad.glb", "Assimp Error: invalid" } };
  const std::vector<std::string> messages = { "[Error] first", "[Info] second" };

  const auto lines = projectErrorList::lines(failures, messages);

  ASSERT_EQ(lines.size(), 3u);
  EXPECT_EQ(lines[0], "[Error] Model 'bad.glb' failed to load: Assimp Error: invalid");
  EXPECT_EQ(lines[1], "[Error] first");
  EXPECT_EQ(lines[2], "[Info] second");
}

TEST(ProjectErrorListTest, AssetFailureAloneIsNotEmptyAndNoMessagesNeeded)
{
  const auto lines = projectErrorList::lines({ { "Texture", "t.png", "corrupt" } }, {});

  ASSERT_EQ(lines.size(), 1u);
  EXPECT_NE(lines[0].find("t.png"), std::string::npos);
  EXPECT_NE(lines[0].find("corrupt"), std::string::npos);
}

TEST(ProjectErrorListTest, MessagesAloneAndNothingAtAll)
{
  EXPECT_EQ(projectErrorList::lines({}, { "[Error] x" }).size(), 1u);
  EXPECT_TRUE(projectErrorList::lines({}, {}).empty());
}
