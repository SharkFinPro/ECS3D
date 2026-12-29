#include <gtest/gtest.h>

#include "ScriptFaultView.h"

#include <string>
#include <vector>
#include <uuid.h>

namespace {
  const auto objectUUID = uuids::uuid::from_string("11111111-2222-3333-4444-555555555555").value();

  ScriptFault playerFault()
  {
    return { objectUUID, "PlayerScript", "fixedUpdate", "InvalidOperationException: boom" };
  }
}

TEST(ScriptFaultView, ReplacesItsListAndKeepsItOnABadMessage)
{
  ScriptFaultView view;
  view.receive(replication::buildScriptFaults({ playerFault() }, true));

  EXPECT_THROW(view.receive(net::Message(net::MessageType::scriptFaults)), net::MessageError);
  EXPECT_EQ(view.report().total, 1u);

  view.receive(replication::buildScriptFaults({}, true));
  EXPECT_EQ(view.report().total, 0u);
}

TEST(ScriptFaultText, TheClientLineCarriesNoExceptionText)
{
  EXPECT_EQ(scriptFaultText::clientLine({}), "");
  EXPECT_EQ(scriptFaultText::clientLine({ 1, { playerFault() } }), "Script PlayerScript stopped after an error");
  EXPECT_EQ(scriptFaultText::clientLine({ 4, { playerFault() } }), "4 scripts stopped after an error");
}

TEST(ScriptFaultView, FindsAFaultByOwnerAndClass)
{
  const auto sceneUUID = uuids::uuid::from_string("66666666-7777-8888-9999-aaaaaaaaaaaa").value();
  ScriptFaultView view;
  view.receive(replication::buildScriptFaults({ playerFault() }, true));

  ASSERT_NE(view.faultOf(objectUUID, "PlayerScript"), nullptr);
  EXPECT_EQ(view.faultOf(sceneUUID, "PlayerScript"), nullptr);
  EXPECT_EQ(view.faultOf(objectUUID, "Other"), nullptr);
}

TEST(ScriptFaultText, ASelectionSaysHowManyOfItsObjectsStopped)
{
  const auto runningUUID = uuids::uuid::from_string("66666666-7777-8888-9999-aaaaaaaaaaaa").value();
  const std::vector selected{ runningUUID, objectUUID };
  const auto ownerOf = [](const uuids::uuid& owner)
  {
    return scriptFaultText::Owner{ owner == objectUUID ? "Player" : "Other", false };
  };
  ScriptFaultView view;
  view.receive(replication::buildScriptFaults({ playerFault() }, true));

  EXPECT_EQ(scriptFaultText::selectionLine(view, selected, "PlayerScript", ownerOf),
            "Stopped on 1 of 2 objects. 'Player' stopped in fixedUpdate: InvalidOperationException: boom");
  EXPECT_EQ(scriptFaultText::selectionLine(view, selected, "Other", ownerOf), "");
}

TEST(ScriptFaultText, TheEditorLinesNameTheScriptItsOwnerAndTheCause)
{
  const auto sceneUUID = uuids::uuid::from_string("66666666-7777-8888-9999-aaaaaaaaaaaa").value();
  const ScriptFaultReport report{ 3, { playerFault(), { sceneUUID, "DayNight", "", "" } } };

  const auto lines = scriptFaultText::problemLines(report, [&sceneUUID](const uuids::uuid& owner)
  {
    return owner == sceneUUID ? scriptFaultText::Owner{ "Main", true } : scriptFaultText::Owner{ "Player", false };
  });

  const std::vector<std::string> expected{
    "[Error] Script 'PlayerScript' on 'Player' stopped in fixedUpdate: InvalidOperationException: boom",
    "[Error] Scene script 'DayNight' in scene 'Main' stopped after an error",
    "[Error] 1 more stopped script is not listed"
  };
  EXPECT_EQ(lines, expected);
  EXPECT_EQ(scriptFaultText::inspectorLine(playerFault()),
            "Stopped in fixedUpdate: InvalidOperationException: boom");
}
