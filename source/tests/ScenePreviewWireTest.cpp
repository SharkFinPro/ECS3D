#include <gtest/gtest.h>

#include "ComponentRegistration.h"
#include "ComponentRegistry.h"
#include "NewUuid.h"
#include "ScenePreviewWire.h"
#include "WireTruncation.h"
#include "WireTypes.h"
#include "objects/components/Component.h"
#include "objects/components/Environment.h"
#include "objects/components/LightRenderer.h"
#include "objects/components/Script.h"
#include "objects/components/Transform.h"

#include <Protocol.h>
#include <glm/vec3.hpp>
#include <nlohmann/json.hpp>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <memory>
#include <string>
#include <vector>

namespace {
  constexpr float notANumber = std::numeric_limits<float>::quiet_NaN();

  ScenePreviewRequest someRequest(const std::optional<float> time = 0.25f)
  {
    return { .scene = newUuid(), .className = "DayNightCycle", .on = true, .time = time };
  }

  ScenePreviewAnswer shownAnswer()
  {
    const auto script = std::make_shared<Script>("Spin");
    script->setFields(nlohmann::json::array({ { { "name", "speed" }, { "type", "float" }, { "value", 2.0 } } }));

    ScenePreviewAnswer answer{ .scene = newUuid(), .className = "DayNightCycle",
                               .result = ScenePreviewResult::shown, .time = 0.75f };
    answer.changes = {
      { newUuid(), std::make_shared<Transform>(glm::vec3(1, 2, 3), glm::vec3(2), glm::vec3(10, 20, 30)) },
      { newUuid(), std::make_shared<LightRenderer>() },
      { newUuid(), std::make_shared<Environment>() },
      { newUuid(), script }
    };

    return answer;
  }

  std::vector<uint8_t> packed(const Component& component)
  {
    net::Message message(net::MessageType::undefined);
    component.pack(message);
    return { message.bytes().begin(), message.bytes().end() };
  }

  class ScenePreviewWireTest : public ::testing::Test {
  protected:
    ScenePreviewWireTest()
    {
      registerDataComponents(registry);
    }

    void expectRefused(const net::Message& message) const
    {
      EXPECT_THROW(static_cast<void>(replication::readScenePreview(message, registry)), net::MessageError);
    }

    static void expectRequestRefused(const net::Message& message)
    {
      EXPECT_THROW(static_cast<void>(replication::readPreviewSceneScript(message)), net::MessageError);
    }

    // The header of a shown answer, up to the change count.
    static net::Message shownHeader(const uint32_t count, const float time = 0.5f)
    {
      net::Message message(net::MessageType::scenePreview);
      message.write(newUuid());
      message.writeString("Cycle");
      message.write(ScenePreviewResult::shown);
      message.write(time);
      message.write(count);
      return message;
    }

    ComponentRegistry registry;
  };
}

TEST_F(ScenePreviewWireTest, ARequestRoundTripsWithAndWithoutATime)
{
  for (const auto& sent : { someRequest(), someRequest(std::nullopt),
                            ScenePreviewRequest{ .scene = newUuid(), .className = std::string(256, 'c') } })
  {
    const auto message = replication::buildPreviewSceneScript(sent);
    EXPECT_EQ(message.getType(), net::MessageType::previewSceneScript);

    const auto received = replication::readPreviewSceneScript(message);
    EXPECT_EQ(received.scene, sent.scene);
    EXPECT_EQ(received.className, sent.className);
    EXPECT_EQ(received.on, sent.on);
    EXPECT_EQ(received.time, sent.time);
  }
}

TEST_F(ScenePreviewWireTest, ABadRequestIsRefused)
{
  auto request = someRequest();

  request.scene = {};
  expectRequestRefused(replication::buildPreviewSceneScript(request));

  for (const auto& className : { std::string(), std::string(257, 'c') })
  {
    request = someRequest();
    request.className = className;
    expectRequestRefused(replication::buildPreviewSceneScript(request));
  }

  for (const float time : { notANumber, std::numeric_limits<float>::infinity(), -0.01f, 1.01f })
  {
    expectRequestRefused(replication::buildPreviewSceneScript(someRequest(time)));
  }

  auto longer = replication::buildPreviewSceneScript(someRequest());
  longer.write(uint8_t{ 0 });
  expectRequestRefused(longer);
}

TEST_F(ScenePreviewWireTest, EveryPrefixOfARequestIsRefused)
{
  for (const auto time : { std::optional<float>(1.0f), std::optional<float>() })
  {
    wiretest::forEachProperPrefix(replication::buildPreviewSceneScript(someRequest(time)),
                                  [](const net::Message& prefix, std::size_t) { expectRequestRefused(prefix); });
  }
}

TEST_F(ScenePreviewWireTest, AShownAnswerRoundTripsItsComponents)
{
  const auto sent = shownAnswer();
  const auto message = replication::buildScenePreview(sent);
  EXPECT_EQ(message.getType(), net::MessageType::scenePreview);

  const auto received = replication::readScenePreview(message, registry);

  EXPECT_EQ(received.scene, sent.scene);
  EXPECT_EQ(received.className, sent.className);
  EXPECT_EQ(received.result, ScenePreviewResult::shown);
  EXPECT_EQ(received.time, sent.time);
  ASSERT_EQ(received.changes.size(), sent.changes.size());

  for (std::size_t i = 0; i < sent.changes.size(); ++i)
  {
    EXPECT_EQ(received.changes[i].objectUUID, sent.changes[i].objectUUID);
    EXPECT_NE(received.changes[i].component, sent.changes[i].component);
    EXPECT_EQ(packed(*received.changes[i].component), packed(*sent.changes[i].component));
  }
}

TEST_F(ScenePreviewWireTest, FailedAndEndedCarryNoTimeOrChanges)
{
  for (const auto result : { ScenePreviewResult::failed, ScenePreviewResult::ended })
  {
    auto sent = shownAnswer();
    sent.result = result;

    const auto received = replication::readScenePreview(replication::buildScenePreview(sent), registry);

    EXPECT_EQ(received.result, result);
    EXPECT_EQ(received.time, 0.0f);
    EXPECT_TRUE(received.changes.empty());
  }
}

TEST_F(ScenePreviewWireTest, ABadAnswerIsRefused)
{
  auto answer = shownAnswer();

  answer.scene = {};
  expectRefused(replication::buildScenePreview(answer));

  answer = shownAnswer();
  answer.className.clear();
  expectRefused(replication::buildScenePreview(answer));

  answer = shownAnswer();
  answer.result = static_cast<ScenePreviewResult>(3);
  expectRefused(replication::buildScenePreview(answer));

  answer = shownAnswer();
  answer.time = notANumber;
  expectRefused(replication::buildScenePreview(answer));

  answer = shownAnswer();
  answer.changes.front().objectUUID = {};
  expectRefused(replication::buildScenePreview(answer));

  auto longer = replication::buildScenePreview(shownAnswer());
  longer.write(uint8_t{ 0 });
  expectRefused(longer);
}

TEST_F(ScenePreviewWireTest, AnUnknownOrNonFiniteComponentIsRefused)
{
  for (const auto type : { ComponentType::collider, ComponentType::count, static_cast<ComponentType>(255) })
  {
    auto message = shownHeader(1);
    message.write(newUuid());
    message.write(type);
    expectRefused(message);
  }

  auto message = shownHeader(1);
  message.write(newUuid());
  message.write(ComponentType::transform);
  message.write(glm::vec3(notANumber));
  message.write(glm::vec3(0));
  message.write(glm::vec3(1));
  expectRefused(message);

  auto script = shownHeader(1);
  script.write(newUuid());
  script.write(ComponentType::script);
  script.writeString("Spin");
  script.writeString("not json");
  expectRefused(script);
}

TEST_F(ScenePreviewWireTest, ACountThePayloadCannotHoldIsRefusedBeforeItIsUsed)
{
  expectRefused(shownHeader(std::numeric_limits<uint32_t>::max()));
  expectRefused(shownHeader(1));
}

TEST_F(ScenePreviewWireTest, EveryPrefixOfAnAnswerIsRefused)
{
  wiretest::forEachProperPrefix(replication::buildScenePreview(shownAnswer()),
                                [this](const net::Message& prefix, std::size_t) { expectRefused(prefix); });
}
