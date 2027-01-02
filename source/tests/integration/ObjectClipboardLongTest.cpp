#include <gtest/gtest.h>

#include "ObjectClipboardFixtures.h"
#include <EditBroadcast.h>
#include <Replication.h>

#include <cstddef>
#include <string>

namespace {
  using namespace objectClipboardFixtures;
  using namespace objectManagerFixtures;
}

TEST(ObjectClipboardLong, RefusesAnEditThatOutgrowsWhatCanBeSent)
{
  const auto scene = makeScene();
  const auto object = addObject(scene, "Object");
  addReferenceScript(scene, object, unknownUUID());
  auto content = contentOf(copied(scene, { object->getUUID() }));
  content[0]["object"]["scripts"][0]["fields"] = "@";
  const auto text = textOf(content);

  // 1e9 is written back as 1000000000.0, so the edit is about three times the text.
  const auto withFields = [&text](const std::size_t count) {
    std::string fields = "[";
    for (std::size_t i = 0; i < count; ++i)
    {
      fields += "1e9,";
    }
    fields.back() = ']';

    auto result = text;
    return result.replace(result.find("\"@\""), 3, fields);
  };

  ASSERT_FALSE(pasted(scene, withFields(10)).is_null());

  const auto large = withFields(3'000'000);
  ASSERT_LT(large.size(), replication::maxCreatedObjectBytes);
  EXPECT_NE(refusal(scene, large).find("too large"), std::string::npos);
}
