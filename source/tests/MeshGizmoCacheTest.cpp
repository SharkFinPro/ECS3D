#include <gtest/gtest.h>

#include <MeshGizmoCache.h>
#include <objects/components/collisions/TriangleMesh.h>

#include <glm/vec3.hpp>
#include <memory>
#include <stdexcept>
#include <vector>

namespace {
  struct FakeModel {};
  struct FakeObject {
    std::shared_ptr<FakeModel> model;
  };

  std::shared_ptr<const TriangleMesh> triangle(const float size)
  {
    return TriangleMesh::create({ { 0, 0, 0 }, { 0, 0, size }, { size, 0, 0 } }, { 0, 1, 2 });
  }

  class MeshGizmoCacheTest : public testing::Test {
  protected:
    auto releaser()
    {
      return [this](const auto&) { ++m_released; };
    }

    std::shared_ptr<FakeObject> get(const uuids::uuid& owner, const std::shared_ptr<const TriangleMesh>& mesh)
    {
      return m_cache.get(owner, mesh,
        [this](const TriangleMesh&) {
          ++m_models;
          return m_modelsFail ? nullptr : std::make_shared<FakeModel>();
        },
        [this](const std::shared_ptr<FakeModel>& model) {
          ++m_objects;
          return std::make_shared<FakeObject>(FakeObject{ model });
        },
        releaser());
    }

    MeshGizmoCache<FakeModel, FakeObject> m_cache;
    uuids::uuid m_first = *uuids::uuid::from_string("11111111-1111-1111-1111-111111111111");
    uuids::uuid m_second = *uuids::uuid::from_string("22222222-2222-2222-2222-222222222222");
    int m_models = 0;
    int m_objects = 0;
    int m_released = 0;
    bool m_modelsFail = false;
  };
}

TEST_F(MeshGizmoCacheTest, BuildsOneModelForAMeshAndOneObjectForEachOwner)
{
  const auto mesh = triangle(1.0f);

  const auto first = get(m_first, mesh);
  const auto second = get(m_second, mesh);

  ASSERT_NE(first, nullptr);
  ASSERT_NE(second, nullptr);
  EXPECT_NE(first, second);
  EXPECT_EQ(first->model, second->model);
  EXPECT_EQ(get(m_first, mesh), first);
  EXPECT_EQ(m_models, 1);
  EXPECT_EQ(m_objects, 2);
  EXPECT_EQ(m_released, 0);
}

TEST_F(MeshGizmoCacheTest, KeepsTheModelOfALivingMeshWithNoOwner)
{
  const auto mesh = triangle(1.0f);
  static_cast<void>(get(m_first, mesh));
  static_cast<void>(get(m_second, mesh));

  m_cache.drop(m_first, releaser());
  EXPECT_EQ(m_released, 1);
  EXPECT_FALSE(m_cache.holds(m_first));
  EXPECT_TRUE(m_cache.holds(m_second));
  EXPECT_FALSE(m_cache.empty());

  m_cache.drop(m_second, releaser());
  EXPECT_EQ(m_released, 2);
  EXPECT_TRUE(m_cache.empty());

  static_cast<void>(get(m_first, mesh));
  EXPECT_EQ(m_models, 1);
}

TEST_F(MeshGizmoCacheTest, ReleasesTheModelOnceItsMeshIsGoneAndUnowned)
{
  auto mesh = triangle(1.0f);
  static_cast<void>(get(m_first, mesh));

  // Owned: the render object still draws the model.
  mesh.reset();
  m_cache.keepOnly({ m_first }, releaser());
  EXPECT_EQ(m_released, 0);

  m_cache.drop(m_first, releaser());
  EXPECT_EQ(m_released, 2);

  // Unowned first, gone later: the next sweep takes it.
  auto other = triangle(2.0f);
  static_cast<void>(get(m_first, other));
  m_cache.drop(m_first, releaser());
  EXPECT_EQ(m_released, 3);

  other.reset();
  m_cache.keepOnly({}, releaser());
  EXPECT_EQ(m_released, 4);
}

TEST_F(MeshGizmoCacheTest, AnObjectThatCannotBeMadeLeavesNoOwnerBehind)
{
  auto mesh = triangle(1.0f);
  const auto failingObject = [](const std::shared_ptr<FakeModel>&) -> std::shared_ptr<FakeObject> {
    throw std::runtime_error("no render object");
  };

  EXPECT_THROW(static_cast<void>(m_cache.get(m_first, mesh,
                 [](const TriangleMesh&) { return std::make_shared<FakeModel>(); }, failingObject, releaser())),
               std::runtime_error);
  EXPECT_FALSE(m_cache.holds(m_first));

  mesh.reset();
  m_cache.keepOnly({}, releaser());
  EXPECT_EQ(m_released, 1);
}

TEST_F(MeshGizmoCacheTest, AnOwnerGivenAnotherMeshLetsGoOfTheFirst)
{
  const auto one = triangle(1.0f);
  const auto two = triangle(2.0f);
  const auto first = get(m_first, one);
  const auto replaced = get(m_first, two);

  EXPECT_NE(first, replaced);
  EXPECT_EQ(m_models, 2);
  EXPECT_EQ(m_released, 1);
}

TEST_F(MeshGizmoCacheTest, KeepOnlyDropsTheOtherOwners)
{
  const auto one = triangle(1.0f);
  const auto two = triangle(2.0f);
  static_cast<void>(get(m_first, one));
  static_cast<void>(get(m_second, two));

  m_cache.keepOnly({ m_second }, releaser());

  EXPECT_FALSE(m_cache.holds(m_first));
  EXPECT_TRUE(m_cache.holds(m_second));
  EXPECT_EQ(m_released, 1);
}

TEST_F(MeshGizmoCacheTest, AFailedBuildIsNotRetried)
{
  m_modelsFail = true;
  const auto mesh = triangle(1.0f);

  EXPECT_EQ(get(m_first, mesh), nullptr);
  EXPECT_EQ(get(m_first, mesh), nullptr);
  EXPECT_EQ(m_models, 1);
  EXPECT_EQ(m_objects, 0);
  EXPECT_TRUE(m_cache.holds(m_first));
}
