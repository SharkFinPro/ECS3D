#include <gtest/gtest.h>

#include "ScriptFaultView.h"

#include <string>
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
