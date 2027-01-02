#include <gtest/gtest.h>

#include <RiggedModelKinds.h>

#include <cstddef>
#include <string>
#include <utility>
#include <vector>

namespace {
  const uuids::uuid model = uuids::uuid::from_string("01234567-89ab-4def-8123-456789abcdef").value();
  const uuids::uuid other = uuids::uuid::from_string("11234567-89ab-4def-8123-456789abcdef").value();

  Skeleton skeletonOfOneBone(const char* name)
  {
    return Skeleton::create({ { name, -1, {} } }).value();
  }

  struct Project {
    AssetRegistry registry;
    int lookups = 0;
    RiggedModelKinds kinds{ [this](const uuids::uuid& asked) {
      ++lookups;
      return rigSkeletonRecord(registry, asked);
    } };

    Project()
    {
      registry.registerAsset({ .uuid = model, .type = AssetType::Model, .path = "assets/a.glb" });
      registry.registerAsset({ .uuid = other, .type = AssetType::Model, .path = "assets/b.glb" });
    }

    std::vector<uuids::uuid> refresh()
    {
      const auto changed = kinds.refresh(registry.getVersion());

      return { changed.begin(), changed.end() };
    }
  };
}

TEST(RiggedModelKinds, AModelWithASkeletonRecordIsARig)
{
  Project project;
  project.registry.registerAsset(makeSkeletonRecord(model, skeletonOfOneBone("hips")));

  EXPECT_NE(project.kinds.skeletonOf(model), nullptr);
  EXPECT_EQ(project.kinds.skeletonOf(other), nullptr);
}

TEST(RiggedModelKinds, ASkeletonAddedLaterAndRemovedAgainIsReported)
{
  Project project;
  EXPECT_TRUE(project.refresh().empty());
  EXPECT_EQ(project.kinds.skeletonOf(model), nullptr);
  EXPECT_EQ(project.kinds.skeletonOf(other), nullptr);

  const auto record = makeSkeletonRecord(model, skeletonOfOneBone("hips"));
  project.registry.registerAsset(record);

  EXPECT_EQ(project.refresh(), std::vector{ model });
  EXPECT_NE(project.kinds.skeletonOf(model), nullptr);

  project.registry.removeAsset(record.uuid);

  EXPECT_EQ(project.refresh(), std::vector{ model });
  EXPECT_EQ(project.kinds.skeletonOf(model), nullptr);
}

TEST(RiggedModelKinds, AModelNamingAnotherSkeletonIsReported)
{
  Project project;
  project.registry.registerAsset(makeSkeletonRecord(model, skeletonOfOneBone("hips")));
  const auto shared = makeSkeletonRecord(other, skeletonOfOneBone("root"));
  project.registry.registerAsset(shared);
  static_cast<void>(project.refresh());
  const auto before = project.kinds.skeletonOf(model);
  static_cast<void>(project.kinds.skeletonOf(other));

  ASSERT_TRUE(project.registry.setModelSkeleton(model, shared.uuid));

  EXPECT_EQ(project.refresh(), std::vector{ model });
  EXPECT_NE(project.kinds.skeletonOf(model), before);
  EXPECT_EQ(project.kinds.skeletonOf(model), project.registry.skeleton(shared.uuid));
}

TEST(RiggedModelKinds, AnObjectOfTheOtherKindIsOutdated)
{
  EXPECT_TRUE(isOutdatedKind(false, true));
  EXPECT_TRUE(isOutdatedKind(true, false));
  EXPECT_FALSE(isOutdatedKind(true, true));
  EXPECT_FALSE(isOutdatedKind(false, false));
}

TEST(RiggedModelKinds, AReadOfTheOtherKindIsOfNoUse)
{
  EXPECT_TRUE(readMatchesKind(true, true));
  EXPECT_TRUE(readMatchesKind(false, false));
  EXPECT_FALSE(readMatchesKind(false, true));
  EXPECT_FALSE(readMatchesKind(true, false));
}

TEST(RiggedModelKinds, ARigFailureIsKeptOnlyWhileTheModelIsARig)
{
  struct Failure {
    std::string key;
  };

  Project project;
  const auto record = makeSkeletonRecord(model, skeletonOfOneBone("hips"));
  project.registry.registerAsset(record);

  std::vector<Failure> failures{ { uuids::to_string(model) }, { uuids::to_string(other) }, { "no uuid" } };
  keepRigFailures(failures, project.registry);

  ASSERT_EQ(failures.size(), 1u);
  EXPECT_EQ(failures.front().key, uuids::to_string(model));

  project.registry.removeAsset(record.uuid);
  keepRigFailures(failures, project.registry);

  EXPECT_TRUE(failures.empty());
}

TEST(RiggedModelKinds, AModelIsNotAskedAgainWhileTheVersionStands)
{
  Project project;
  static_cast<void>(project.refresh());

  static_cast<void>(project.kinds.skeletonOf(model));
  static_cast<void>(project.kinds.skeletonOf(model));
  static_cast<void>(project.refresh());
  EXPECT_EQ(project.lookups, 1);

  project.registry.registerAsset(makeSkeletonRecord(model, skeletonOfOneBone("hips")));
  static_cast<void>(project.refresh());
  static_cast<void>(project.kinds.skeletonOf(model));
  EXPECT_EQ(project.lookups, 2);

  project.kinds.clear();
  static_cast<void>(project.kinds.skeletonOf(model));
  EXPECT_EQ(project.lookups, 3);
}
