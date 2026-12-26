#include <gtest/gtest.h>

#include "EditorConnectionState.h"
#include <cstring>

TEST(EditorConnectionStateTest, EditableServerIsConnectedWithNoBadge)
{
  const auto state = editorConnectionForEditStatus(true);

  EXPECT_EQ(state, EditorConnectionState::connected);
  EXPECT_EQ(editorConnectionBadge(state), nullptr);
  EXPECT_EQ(editorConnectionPanelNotice(state), nullptr);
}

TEST(EditorConnectionStateTest, NonEditServerKeepsTheReadOnlyWording)
{
  const auto state = editorConnectionForEditStatus(false);

  EXPECT_EQ(state, EditorConnectionState::readOnlyServer);
  EXPECT_STREQ(editorConnectionBadge(state), "READ-ONLY (server not in edit mode)");
  EXPECT_STREQ(editorConnectionPanelNotice(state), "Read-only - server is not in edit mode");
}

TEST(EditorConnectionStateTest, DropAfterASessionReadsAsDisconnected)
{
  const auto state = editorConnectionAfterLoss(true, true);

  EXPECT_EQ(state, EditorConnectionState::connectionLost);
  EXPECT_STREQ(editorConnectionBadge(state), "Disconnected from server");
  EXPECT_STREQ(editorConnectionPanelNotice(state), "Read-only - disconnected from the server");
  EXPECT_EQ(std::strstr(editorConnectionBadge(state), "not in edit mode"), nullptr);
}

TEST(EditorConnectionStateTest, ExternalServerDropBeforeAnyMessageReadsAsRejected)
{
  const auto state = editorConnectionAfterLoss(false, true);

  EXPECT_EQ(state, EditorConnectionState::editTokenRejected);
  for (const char* message : { editorConnectionBadge(state), editorConnectionPanelNotice(state),
                               editorConnectionLogMessage(state) })
  {
    EXPECT_NE(std::strstr(message, "--token"), nullptr) << message;
    EXPECT_NE(std::strstr(message, "full"), nullptr) << message;
  }
  EXPECT_EQ(std::strstr(editorConnectionBadge(state), "not in edit mode"), nullptr);
}

TEST(EditorConnectionStateTest, SpawnedServerDropBeforeAnyMessageIsALostConnection)
{
  EXPECT_EQ(editorConnectionAfterLoss(false, false), EditorConnectionState::connectionLost);
}

TEST(EditorConnectionStateTest, ARefusedTokenReadsAsRejectedUntilTheNextConnect)
{
  EditorConnectionTracker tracker;
  tracker.onTokenRejected();

  EXPECT_EQ(tracker.state(), EditorConnectionState::editTokenRejected);
  tracker.onEditStatus(true);
  EXPECT_EQ(tracker.state(), EditorConnectionState::editTokenRejected);

  tracker.onConnect();
  EXPECT_EQ(tracker.state(), EditorConnectionState::connected);
}

TEST(EditorConnectionStateTest, TrackerStartsConnected)
{
  const EditorConnectionTracker tracker;

  EXPECT_EQ(tracker.state(), EditorConnectionState::connected);
  EXPECT_FALSE(tracker.isLost());
}

TEST(EditorConnectionStateTest, TrackerMessageThenLossIsALostConnection)
{
  EditorConnectionTracker tracker;
  tracker.onConnect();
  tracker.onServerMessage();
  tracker.onEditStatus(true);
  tracker.onLoss(true);

  EXPECT_EQ(tracker.state(), EditorConnectionState::connectionLost);
  EXPECT_TRUE(tracker.isLost());
}

TEST(EditorConnectionStateTest, TrackerExternalLossWithNoMessageIsRejected)
{
  EditorConnectionTracker tracker;
  tracker.onConnect();
  tracker.onLoss(true);

  EXPECT_EQ(tracker.state(), EditorConnectionState::editTokenRejected);
}

TEST(EditorConnectionStateTest, TrackerSpawnedLossWithNoMessageIsALostConnection)
{
  EditorConnectionTracker tracker;
  tracker.onConnect();
  tracker.onLoss(false);

  EXPECT_EQ(tracker.state(), EditorConnectionState::connectionLost);
}

TEST(EditorConnectionStateTest, TrackerConnectResetsALostSession)
{
  EditorConnectionTracker tracker;
  tracker.onServerMessage();
  tracker.onLoss(true);
  ASSERT_EQ(tracker.state(), EditorConnectionState::connectionLost);

  tracker.onConnect();
  EXPECT_EQ(tracker.state(), EditorConnectionState::connected);

  tracker.onLoss(true);
  EXPECT_EQ(tracker.state(), EditorConnectionState::editTokenRejected);
}

TEST(EditorConnectionStateTest, TrackerEditStatusAfterLossStaysLost)
{
  EditorConnectionTracker tracker;
  tracker.onServerMessage();
  tracker.onLoss(true);

  tracker.onEditStatus(true);
  EXPECT_EQ(tracker.state(), EditorConnectionState::connectionLost);

  tracker.onEditStatus(false);
  EXPECT_EQ(tracker.state(), EditorConnectionState::connectionLost);
}

TEST(EditorConnectionStateTest, TrackerReadOnlyServerThenEditableTracksTheStatus)
{
  EditorConnectionTracker tracker;
  tracker.onServerMessage();
  tracker.onEditStatus(false);

  EXPECT_EQ(tracker.state(), EditorConnectionState::readOnlyServer);
  EXPECT_FALSE(tracker.isLost());

  tracker.onEditStatus(true);
  EXPECT_EQ(tracker.state(), EditorConnectionState::connected);
}

TEST(EditorConnectionStateTest, TrackerReadOnlyServerThenLossIsALostConnection)
{
  EditorConnectionTracker tracker;
  tracker.onServerMessage();
  tracker.onEditStatus(false);
  tracker.onLoss(true);

  EXPECT_EQ(tracker.state(), EditorConnectionState::connectionLost);
}

TEST(EditorConnectionStateTest, EveryNonConnectedStateHasAUniqueBadgeAndNotice)
{
  const EditorConnectionState states[] = {EditorConnectionState::readOnlyServer, EditorConnectionState::connectionLost,
                                          EditorConnectionState::editTokenRejected,
                                          EditorConnectionState::notConnected};

  for (const auto a : states)
  {
    ASSERT_NE(editorConnectionBadge(a), nullptr);
    ASSERT_NE(editorConnectionPanelNotice(a), nullptr);

    for (const auto b : states)
    {
      if (a != b)
      {
        EXPECT_STRNE(editorConnectionBadge(a), editorConnectionBadge(b));
        EXPECT_STRNE(editorConnectionPanelNotice(a), editorConnectionPanelNotice(b));
      }
    }
  }
}

TEST(EditorConnectionStateTest, LogMessagesNameTheCause)
{
  EXPECT_NE(std::strstr(editorConnectionLogMessage(EditorConnectionState::editTokenRejected), "token"), nullptr);
  EXPECT_NE(std::strstr(editorConnectionLogMessage(EditorConnectionState::connectionLost), "was lost"), nullptr);
  EXPECT_NE(editorConnectionLogMessage(EditorConnectionState::connected), nullptr);
  EXPECT_NE(editorConnectionLogMessage(EditorConnectionState::readOnlyServer), nullptr);
}

TEST(EditorConnectionStateTest, FailedInitialConnectReadsAsNotConnected)
{
  EditorConnectionTracker tracker;
  tracker.onConnect();
  ASSERT_EQ(editorConnectionBadge(tracker.state()), nullptr);

  tracker.onConnectFailed();

  EXPECT_EQ(tracker.state(), EditorConnectionState::notConnected);
  ASSERT_NE(editorConnectionBadge(tracker.state()), nullptr);
  EXPECT_STREQ(editorConnectionBadge(tracker.state()), "Not connected to a server");
  EXPECT_NE(editorConnectionPanelNotice(tracker.state()), nullptr);
  EXPECT_NE(std::strstr(editorConnectionLogMessage(tracker.state()), "Could not connect"), nullptr);
  EXPECT_TRUE(tracker.isLost());
}

TEST(EditorConnectionStateTest, ConnectingIsNotEditableUntilConnected)
{
  EditorConnectionTracker tracker;

  tracker.onConnecting();
  tracker.onEditStatus(true);

  EXPECT_EQ(tracker.state(), EditorConnectionState::notConnected);

  tracker.onConnect();

  EXPECT_EQ(tracker.state(), EditorConnectionState::connected);
}

TEST(EditorConnectionStateTest, ReconnectAfterAFailedConnectClearsTheBadge)
{
  EditorConnectionTracker tracker;
  tracker.onConnectFailed();
  tracker.onEditStatus(true);
  EXPECT_EQ(tracker.state(), EditorConnectionState::notConnected);

  tracker.onConnect();
  tracker.onServerMessage();
  tracker.onEditStatus(true);

  EXPECT_EQ(tracker.state(), EditorConnectionState::connected);
  EXPECT_EQ(editorConnectionBadge(tracker.state()), nullptr);
}

TEST(EditorConnectionStateTest, SoundFollowsTheConnectionAcrossALossAndARejoin)
{
  EditorConnectionTracker tracker;
  tracker.onConnecting();
  EXPECT_EQ(tracker.audibleStatus(SceneStatus::running), SceneStatus::stopped);

  tracker.onConnect();
  EXPECT_EQ(tracker.audibleStatus(SceneStatus::running), SceneStatus::running);
  EXPECT_EQ(tracker.audibleStatus(SceneStatus::paused), SceneStatus::paused);

  tracker.onServerMessage();
  tracker.onLoss(true);
  EXPECT_EQ(tracker.audibleStatus(SceneStatus::running), SceneStatus::stopped);

  tracker.onConnecting();
  tracker.onTokenRejected();
  EXPECT_EQ(tracker.audibleStatus(SceneStatus::running), SceneStatus::stopped);

  tracker.onConnecting();
  tracker.onConnect();
  EXPECT_EQ(tracker.audibleStatus(SceneStatus::running), SceneStatus::running);
}

TEST(EditorConnectionStateTest, AReadOnlyServerIsStillHeard)
{
  EditorConnectionTracker tracker;
  tracker.onEditStatus(false);

  EXPECT_EQ(tracker.audibleStatus(SceneStatus::running), SceneStatus::running);
}
