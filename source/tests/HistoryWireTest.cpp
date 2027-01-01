#include <gtest/gtest.h>

#include "edits/HistoryWire.h"

#include <algorithm>
#include <cstdint>
#include <string>
#include <vector>

namespace {
  net::Message messageOf(const net::MessageType type, const std::vector<uint8_t>& payload)
  {
    return net::Message(type, payload);
  }

  bool samePayload(const net::Message& first, const net::Message& second)
  {
    return std::ranges::equal(first.bytes(), second.bytes());
  }
}

TEST(HistoryWire, AStepRoundTripsEveryMessageAnUndoSends)
{
  for (const auto type : { net::MessageType::editComponent, net::MessageType::sceneEdit, net::MessageType::addAsset,
                           net::MessageType::renameAsset, net::MessageType::removeAsset,
                           net::MessageType::terrainEdit, net::MessageType::setModelSkeleton })
  {
    SCOPED_TRACE(net::messageTypeName(type));
    const auto inner = messageOf(type, { 1, 2, 3 });

    const auto step = edits::unpackHistoryStep(edits::packHistoryStep(42, inner));

    ASSERT_TRUE(step.has_value());
    EXPECT_EQ(step->entryId, 42u);
    EXPECT_EQ(step->inner.getType(), type);
    EXPECT_TRUE(samePayload(step->inner, inner));
  }
}

TEST(HistoryWire, AStepRefusesInnerTypesAnUndoNeverSends)
{
  for (const auto type : { net::MessageType::undefined, net::MessageType::loadProject, net::MessageType::sceneControl,
                           net::MessageType::terrainChunks, net::MessageType::projectRoot,
                           net::MessageType::historyStep, net::MessageType::historyRefused })
  {
    SCOPED_TRACE(net::messageTypeName(type));
    EXPECT_FALSE(edits::unpackHistoryStep(edits::packHistoryStep(1, messageOf(type, { 1 }))).has_value());
  }
}

TEST(HistoryWire, AStepRefusesAnotherMessageTypeAndATruncatedHeader)
{
  const auto packed = edits::packHistoryStep(7, messageOf(net::MessageType::sceneEdit, {}));
  ASSERT_TRUE(edits::unpackHistoryStep(packed).has_value());

  const std::vector<uint8_t> bytes(packed.bytes().begin(), packed.bytes().end());
  EXPECT_FALSE(edits::unpackHistoryStep(messageOf(net::MessageType::sceneEdit, bytes)).has_value());

  for (std::size_t length = 0; length < bytes.size(); ++length)
  {
    const std::vector<uint8_t> cut(bytes.begin(), bytes.begin() + static_cast<std::ptrdiff_t>(length));
    EXPECT_FALSE(edits::unpackHistoryStep(messageOf(net::MessageType::historyStep, cut)).has_value()) << length;
  }
}

TEST(HistoryWire, ARefusalRoundTripsAndBoundsItsReason)
{
  const auto refusal = edits::unpackHistoryRefusal(edits::packHistoryRefusal(9, "no such object"));
  ASSERT_TRUE(refusal.has_value());
  EXPECT_EQ(refusal->entryId, 9u);
  EXPECT_EQ(refusal->reason, "no such object");

  const std::string longReason(edits::maxHistoryRefusalReason + 50, 'x');
  const auto cut = edits::unpackHistoryRefusal(edits::packHistoryRefusal(9, longReason));
  ASSERT_TRUE(cut.has_value());
  EXPECT_EQ(cut->reason.size(), edits::maxHistoryRefusalReason);
}

TEST(HistoryWire, ARefusalRefusesBadData)
{
  const auto packed = edits::packHistoryRefusal(9, "reason");
  const std::vector<uint8_t> bytes(packed.bytes().begin(), packed.bytes().end());

  EXPECT_FALSE(edits::unpackHistoryRefusal(messageOf(net::MessageType::historyStep, bytes)).has_value());

  for (std::size_t length = 0; length < bytes.size(); ++length)
  {
    const std::vector<uint8_t> cut(bytes.begin(), bytes.begin() + static_cast<std::ptrdiff_t>(length));
    EXPECT_FALSE(edits::unpackHistoryRefusal(messageOf(net::MessageType::historyRefused, cut)).has_value()) << length;
  }

  auto trailing = bytes;
  trailing.push_back(0);
  EXPECT_FALSE(edits::unpackHistoryRefusal(messageOf(net::MessageType::historyRefused, trailing)).has_value());

  net::Message oversized(net::MessageType::historyRefused);
  oversized.write(std::uint64_t{ 9 });
  oversized.writeString(std::string(edits::maxHistoryRefusalReason + 1, 'x'));
  EXPECT_FALSE(edits::unpackHistoryRefusal(oversized).has_value());
}

TEST(EditVerdict, AThrowBeforeTheEditAppliedRefusesIt)
{
  edits::EditVerdict verdict;
  verdict.noteThrow();

  EXPECT_TRUE(verdict.refusal().has_value());
}

TEST(EditVerdict, AThrowAfterTheEditAppliedRefusesNothing)
{
  edits::EditVerdict verdict;
  verdict.noteApplied();
  verdict.noteThrow();

  EXPECT_FALSE(verdict.refusal().has_value());
}

TEST(EditVerdict, AThrowKeepsTheReasonAlreadyGivenAndResetForgetsIt)
{
  edits::EditVerdict verdict;
  verdict.refuse("no such object");
  verdict.noteThrow();

  EXPECT_EQ(verdict.refusal(), std::optional<std::string>("no such object"));

  verdict.noteApplied();
  verdict.reset();
  EXPECT_FALSE(verdict.refusal().has_value());
  verdict.noteThrow();
  EXPECT_TRUE(verdict.refusal().has_value());
}
