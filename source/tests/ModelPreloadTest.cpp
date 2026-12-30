#include <ModelPreload.h>
#include <assets/AssetRegistry.h>

#include <gtest/gtest.h>

#include <NewUuid.h>

#include <algorithm>
#include <map>
#include <string>
#include <vector>

namespace {
  class ModelPreloadTest : public testing::Test {
  protected:
    uuids::uuid addRecord(const std::string& path)
    {
      const auto uuid = newUuid();
      m_records[uuid] = { .uuid = uuid, .type = AssetType::Model, .path = path };

      return uuid;
    }

    // The record paths picked, with the keys in wasAsked already asked of the cache.
    std::vector<std::string> picked(const std::vector<uuids::uuid>& asked,
                                    const std::vector<std::string>& wasAsked = {}) const
    {
      std::vector<std::string> paths;

      for (const auto& model : pickModelsToRead(asked,
             [&wasAsked](const std::string& key) { return std::ranges::find(wasAsked, key) != wasAsked.end(); },
             [this](const uuids::uuid& uuid) -> const AssetRecord* {
               const auto found = m_records.find(uuid);
               return found == m_records.end() ? nullptr : &found->second;
             }))
      {
        EXPECT_EQ(model.key, uuids::to_string(model.uuid));
        paths.push_back(model.recordPath);
      }

      return paths;
    }

    std::map<uuids::uuid, AssetRecord> m_records;
  };
}

TEST_F(ModelPreloadTest, EachModelIsPickedOnceInTheOrderAskedFor)
{
  const auto a = addRecord("a.glb");
  const auto b = addRecord("b.glb");

  EXPECT_EQ(picked({ b, a, b, a }), (std::vector<std::string>{ "b.glb", "a.glb" }));
}

TEST_F(ModelPreloadTest, ModelsAlreadyAskedForOrWithoutARecordAreLeftOut)
{
  const auto a = addRecord("a.glb");
  const auto b = addRecord("b.glb");
  const auto c = addRecord("c.glb");

  EXPECT_EQ(picked({ a, newUuid(), b, c }, { uuids::to_string(b) }), (std::vector<std::string>{ "a.glb", "c.glb" }));
}

TEST_F(ModelPreloadTest, FewerThanTwoAreNotWorthReadingTogether)
{
  const auto a = addRecord("a.glb");
  const auto b = addRecord("b.glb");

  EXPECT_TRUE(picked({}).empty());
  EXPECT_TRUE(picked({ a, a, a }).empty());
  EXPECT_TRUE(picked({ a, b }, { uuids::to_string(a) }).empty());
  EXPECT_EQ(picked({ a, b }).size(), 2u);
}
