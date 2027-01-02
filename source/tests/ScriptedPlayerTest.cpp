#include <gtest/gtest.h>

#include "TestScene.h"
#include <ScriptRunner.h>
#include <TestScript.h>
#include <objects/Object.h>
#include <objects/ObjectManager.h>
#include <objects/components/Animator.h>
#include <objects/components/Transform.h>

#include <filesystem>
#include <fstream>
#include <iterator>
#include <regex>
#include <string>
#include <utility>
#include <vector>

using testplayer::CommandKind;
using testplayer::parseScript;
using testplayer::ScriptRunner;
using Status = testplayer::ScriptRunner::Status;

namespace {
  // A runner on a clock the test sets.
  struct Timed {
    double now = 0.0;
    ScriptRunner runner;

    explicit Timed(const std::string& source)
      : runner(parseScript(source).commands, [this] { return now; })
    {}

    Status updateAt(const double seconds, const testplayer::View& view)
    {
      now = seconds;
      return runner.update(view);
    }
  };
}

TEST(ScriptedPlayerParse, ReadsEveryCommand)
{
  const auto script = parseScript(
    "# a comment\r\n"
    "press w\n"
    "release W  # another\n"
    "\n"
    "tap LeftShift\n"
    "wait 1.5\n"
    "expect object \"Big # Box\" within 2\n"
    "expect gone \"Coin\"\n"
    "expect moved \"Coin\" 3\n"
    "expect near \"Coin\" 1 -2 3.5 0.5 within 4\n"
    "expect sound\n"
    "log hello there\n");

  ASSERT_EQ(script.error, "");
  ASSERT_EQ(script.commands.size(), 10u);
  EXPECT_EQ(script.commands[0].key, 'W');
  EXPECT_EQ(script.commands[2].key, 340);
  EXPECT_EQ(script.commands[3].seconds, 1.5);
  EXPECT_EQ(script.commands[4].text, "Big # Box");
  EXPECT_EQ(script.commands[4].seconds, 2.0);
  EXPECT_EQ(script.commands[7].kind, CommandKind::expectNear);
  EXPECT_EQ(script.commands[7].position, glm::vec3(1.0f, -2.0f, 3.5f));
  EXPECT_EQ(script.commands[7].distance, 0.5f);
  EXPECT_EQ(script.commands[9].text, "hello there");
  EXPECT_EQ(script.commands[9].line, 12);
}

TEST(ScriptedPlayerParse, ReadsTheEditorCommands)
{
  const auto script = parseScript("play\npause\nshift \"Lift\" 0 0.5 -1\n");

  ASSERT_EQ(script.error, "");
  ASSERT_EQ(script.commands.size(), 3u);
  EXPECT_EQ(script.commands[0].kind, CommandKind::play);
  EXPECT_EQ(script.commands[1].kind, CommandKind::pause);
  EXPECT_EQ(script.commands[2].kind, CommandKind::shift);
  EXPECT_EQ(script.commands[2].text, "Lift");
  EXPECT_EQ(script.commands[2].position, glm::vec3(0.0f, 0.5f, -1.0f));
}

TEST(ScriptedPlayerParse, ReadsTheAssetCommands)
{
  const std::string model = "11111111-1111-4111-8111-111111111111";
  const std::string skeleton = "22222222-2222-4222-8222-222222222222";
  const std::string nil = "00000000-0000-0000-0000-000000000000";
  const auto script = parseScript("skeleton " + model + " " + skeleton + "\nexpect asset " + skeleton
                                  + "\nexpect skeleton " + model + " " + nil + " within 2\n");

  ASSERT_EQ(script.error, "");
  ASSERT_EQ(script.commands.size(), 3u);
  EXPECT_EQ(script.commands[0].kind, CommandKind::setSkeleton);
  EXPECT_EQ(uuids::to_string(script.commands[0].asset), model);
  EXPECT_EQ(uuids::to_string(script.commands[0].skeleton), skeleton);
  EXPECT_EQ(script.commands[1].kind, CommandKind::expectAsset);
  EXPECT_EQ(uuids::to_string(script.commands[1].asset), skeleton);
  EXPECT_EQ(script.commands[2].kind, CommandKind::expectSkeleton);
  EXPECT_TRUE(script.commands[2].skeleton.is_nil());
  EXPECT_EQ(script.commands[2].seconds, 2.0);
}

TEST(ScriptedPlayerParse, ReadsTheAnimationExpectation)
{
  const std::string clip = "22222222-2222-4222-8222-222222222222";
  const auto script = parseScript("expect animation \"Big Box\" " + clip + " within 2\n");

  ASSERT_EQ(script.error, "");
  ASSERT_EQ(script.commands.size(), 1u);
  EXPECT_EQ(script.commands[0].kind, CommandKind::expectAnimation);
  EXPECT_EQ(script.commands[0].text, "Big Box");
  EXPECT_EQ(uuids::to_string(script.commands[0].asset), clip);
  EXPECT_EQ(script.commands[0].seconds, 2.0);
}

TEST(ScriptedPlayerRunner, AnAnimationExpectationWaitsForThatClip)
{
  const std::string clip = "22222222-2222-4222-8222-222222222222";
  const std::string other = "33333333-3333-4333-8333-333333333333";
  const fixtures::Scene scene;
  const auto box = fixtures::addObject(scene, "Box", glm::vec3(0.0f));
  const testplayer::View view { scene.objectManager.get(), 0 };
  const std::string line = "expect animation \"Box\" " + clip + " within 1\n";

  Timed without(line);
  EXPECT_EQ(without.updateAt(1.0, view), Status::running);
  EXPECT_EQ(without.updateAt(2.0, view), Status::failed);
  EXPECT_EQ(without.runner.failure(), "line 1: there is no object \"Box\" with an Animator within 1 s");

  const auto animator = std::make_shared<Animator>();
  box->addComponent(animator);
  animator->play(uuids::uuid::from_string(other).value(), 0.0f, 0.0f, 0);
  Timed timed(line);
  EXPECT_EQ(timed.runner.update(view), Status::running);
  animator->play(uuids::uuid::from_string(clip).value(), 0.0f, 0.0f, 0);
  EXPECT_EQ(timed.runner.update(view), Status::passed) << timed.runner.failure();

  animator->play(uuids::uuid::from_string(other).value(), 0.0f, 0.0f, 0);
  Timed late(line);
  EXPECT_EQ(late.updateAt(0.0, view), Status::running);
  EXPECT_EQ(late.updateAt(1.0, view), Status::failed);
  EXPECT_EQ(late.runner.failure(),
            "line 1: \"Box\" did not play clip " + clip + " (it plays " + other + ") within 1 s");
}

TEST(ScriptedPlayerParse, SkipsAByteOrderMark)
{
  const auto script = parseScript("\xEF\xBB\xBFpress W\n");

  ASSERT_EQ(script.error, "");
  EXPECT_EQ(script.commands.size(), 1u);
}

TEST(ScriptedPlayerParse, NamesTheLineOfAnError)
{
  const std::vector<std::pair<std::string, std::string>> cases = {
    { "jump", "unknown command" },
    { "press Q Q", "unexpected" },
    { "press Home", "unknown key" },
    { "release W", "not pressed" },
    { "wait soon", "must be a number" },
    { "wait -1", "must not be negative" },
    { "expect object Box", "double quotes" },
    { "expect object \"Box", "must end with a quote" },
    { "expect moved \"Box\"", "missing the distance" },
    { "expect sound after 2", "within <seconds>" },
    { "expect smell", "unknown expectation" },
    { "log", "missing the text" },
    { "skeleton 1 2", "must be a uuid" },
    { "expect asset", "missing the asset" },
    { "expect animation \"Box\" walk", "must be a uuid" },
    { "expect animation \"Box\" 22222222-2222-4222-8222-222222222222 within", "missing the within time" }
  };

  for (const auto& [line, reason] : cases)
  {
    const auto script = parseScript("wait 1\n" + line + "\n");
    EXPECT_TRUE(script.error.starts_with("line 2: ")) << line << ": " << script.error;
    EXPECT_NE(script.error.find(reason), std::string::npos) << line << ": " << script.error;
  }

  EXPECT_NE(parseScript("press W\npress W\n").error.find("already pressed"), std::string::npos);
}

TEST(ScriptedPlayerKeys, MatchTheScriptsKeyEnum)
{
  std::ifstream file(std::filesystem::path(ECS3D_SOURCE_DIR)
                     / "source/libs/scripting/ScriptBridge/components/InputUtils.cs");
  const std::string source { std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>() };
  const auto start = source.find("enum Key");
  ASSERT_NE(start, std::string::npos);
  const std::string body = source.substr(start, source.find('}', start) - start);

  const std::regex entry("([A-Z][A-Z0-9]*)\\s*=\\s*([0-9]+)");
  int count = 0;
  for (std::sregex_iterator it(body.begin(), body.end(), entry); it != std::sregex_iterator(); ++it, ++count)
  {
    EXPECT_EQ(testplayer::keyCode((*it)[1].str()), std::stoi((*it)[2].str())) << (*it)[1].str();
  }

  EXPECT_GT(count, 50);
  EXPECT_EQ(testplayer::keyCode("7"), testplayer::keyCode("DIGIT7"));
}

TEST(ScriptedPlayerRunner, SendsEachKeyChangeAndWaits)
{
  Timed timed("press W\ntap Space\nwait 2\nrelease W\n");
  const testplayer::View view;

  EXPECT_EQ(timed.runner.update(view), Status::running);
  EXPECT_EQ(timed.runner.takeKeyEvents(), (std::vector<KeyEvent>{ { 'W', true } }));
  EXPECT_EQ(timed.runner.update(view), Status::running);
  EXPECT_EQ(timed.runner.takeKeyEvents(), (std::vector<KeyEvent>{ { 32, true }, { 32, false } }));
  EXPECT_EQ(timed.runner.heldKeys(), std::set<int>{ 'W' });

  EXPECT_EQ(timed.runner.update(view), Status::running);
  EXPECT_EQ(timed.updateAt(1.9, view), Status::running);
  EXPECT_TRUE(timed.runner.takeKeyEvents().empty());

  EXPECT_EQ(timed.updateAt(2.0, view), Status::passed);
  EXPECT_EQ(timed.runner.takeKeyEvents(), (std::vector<KeyEvent>{ { 'W', false } }));
  EXPECT_TRUE(timed.runner.heldKeys().empty());
}

TEST(ScriptedPlayerRunner, ExpectationsHoldOnceTheWorldDoes)
{
  const fixtures::Scene scene;
  Timed timed("expect object \"Box\" within 1\n"
              "expect moved \"Box\" 2 within 1\n"
              "expect near \"Box\" 3 0 0 0.5\n"
              "expect sound within 1\n"
              "expect gone \"Ghost\"\n");
  testplayer::View view { scene.objectManager.get(), 0 };

  EXPECT_EQ(timed.runner.update(view), Status::running);
  const auto box = fixtures::addObject(scene, "Box", glm::vec3(0.0f));
  EXPECT_EQ(timed.runner.update(view), Status::running);

  fixtures::transformOf(box)->setPosition({ 3.0f, 0.0f, 0.0f });
  EXPECT_EQ(timed.runner.update(view), Status::running);
  view.soundsHeard = 1;
  EXPECT_EQ(timed.runner.update(view), Status::passed) << timed.runner.failure();
}

TEST(ScriptedPlayerRunner, FailsWithTheLineOnceTheTimeIsUp)
{
  const fixtures::Scene scene;
  fixtures::addObject(scene, "Box", glm::vec3(0.0f));
  const testplayer::View view { scene.objectManager.get(), 1 };

  Timed timed("expect sound\nexpect sound within 2\n");
  EXPECT_EQ(timed.runner.update(view), Status::running);
  EXPECT_EQ(timed.updateAt(2.0, view), Status::failed);
  EXPECT_EQ(timed.runner.failure(), "line 2: no sound was heard within 2 s");

  const std::vector<std::pair<std::string, std::string>> cases = {
    { "expect object \"Ghost\"", "did not appear" },
    { "expect gone \"Box\"", "did not go away" },
    { "expect moved \"Box\" 1", "did not move more than 1 (moved 0)" },
    { "expect near \"Box\" 5 0 0 1", "it is 5 away" },
    { "expect near \"Ghost\" 0 0 0 1", "no object \"Ghost\"" }
  };

  for (const auto& [line, reason] : cases)
  {
    Timed failing(line);
    EXPECT_EQ(failing.runner.update(view), Status::failed) << line;
    EXPECT_NE(failing.runner.failure().find(reason), std::string::npos) << failing.runner.failure();
  }
}
