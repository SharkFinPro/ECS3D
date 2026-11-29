#include <gtest/gtest.h>

#include <FailedAssetList.h>
#include <SharedAssetLoads.h>

#include <string>
#include <unordered_map>
#include <vector>

namespace {
  using Failure = SharedAssetLoads<int>::Failure;

  Failure failure(const uuids::uuid& uuid, const std::string& reason)
  {
    return { uuids::to_string(uuid), "", reason };
  }

  const uuids::uuid idA = uuids::uuid::from_string("00000000-0000-0000-0000-00000000000a").value();
  const uuids::uuid idB = uuids::uuid::from_string("00000000-0000-0000-0000-00000000000b").value();
  const uuids::uuid idGone = uuids::uuid::from_string("00000000-0000-0000-0000-0000000000ff").value();

  AssetRecord record(const uuids::uuid& uuid, const AssetType type, const std::string& path)
  {
    AssetRecord result;
    result.uuid = uuid;
    result.type = type;
    result.path = path;
    return result;
  }
}

class FailedAssetListTest : public testing::Test {
protected:
  void SetUp() override
  {
    m_records[idA] = record(idA, AssetType::Model, "models/a.glb");
    m_records[idB] = record(idB, AssetType::Texture, "textures/b.png");
  }

  [[nodiscard]] std::vector<FailedAsset> collect(const std::vector<Failure>& failures) const
  {
    return failedAssetList::collect(failures, [this](const uuids::uuid& uuid) -> const AssetRecord* {
      const auto it = m_records.find(uuid);
      return it == m_records.end() ? nullptr : &it->second;
    });
  }

  std::unordered_map<uuids::uuid, AssetRecord> m_records;
};

TEST_F(FailedAssetListTest, RegisteredIsKeptAndUnregisteredIsSkipped)
{
  const auto result = collect({ failure(idA, "bad header"), failure(idGone, "gone") });

  ASSERT_EQ(result.size(), 1u);
  EXPECT_EQ(result[0].uuid, idA);
  EXPECT_EQ(result[0].type, AssetType::Model);
  EXPECT_EQ(result[0].path, "models/a.glb");
  EXPECT_EQ(result[0].reason, "bad header");
}

TEST_F(FailedAssetListTest, UnparseableKeyIsSkipped)
{
  const auto result = collect({ Failure{ "not-a-uuid", "", "x" }, failure(idB, "corrupt") });

  ASSERT_EQ(result.size(), 1u);
  EXPECT_EQ(result[0].uuid, idB);
}

TEST_F(FailedAssetListTest, SortsByPathThenUuid)
{
  m_records[idGone] = record(idGone, AssetType::Model, "models/a.glb");
  auto result = collect({ failure(idB, ""), failure(idGone, ""), failure(idA, "") });
  failedAssetList::sortByPath(result);

  ASSERT_EQ(result.size(), 3u);
  EXPECT_EQ(result[0].uuid, idA);
  EXPECT_EQ(result[1].uuid, idGone);
  EXPECT_EQ(result[2].uuid, idB);
}
