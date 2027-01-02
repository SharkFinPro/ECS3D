#include <gtest/gtest.h>

#include <RenderComponents.h>

#include <memory>
#include <vector>

namespace {
  std::shared_ptr<Object> makeObject(const std::vector<std::shared_ptr<Component>>& components)
  {
    return std::make_shared<Object>(components, "Test");
  }
}

TEST(RenderComponents, EachFieldPointsAtTheComponentGetComponentReturns)
{
  const auto object = makeObject({
    std::make_shared<Transform>(),
    std::make_shared<ModelRenderer>(),
    std::make_shared<LightRenderer>(),
    std::make_shared<Environment>(),
    std::make_shared<BoxCollider>()
  });

  const auto found = gatherRenderComponents(*object);

  ASSERT_NE(found.transform, nullptr);
  ASSERT_NE(found.modelRenderer, nullptr);
  ASSERT_NE(found.lightRenderer, nullptr);
  ASSERT_NE(found.box, nullptr);
  ASSERT_NE(found.environment, nullptr);
  EXPECT_EQ(found.environment, object->getComponent<Environment>(ComponentType::environment).get());
  EXPECT_EQ(found.transform, object->getComponent<Transform>(ComponentType::transform).get());
  EXPECT_EQ(found.modelRenderer, object->getComponent<ModelRenderer>(ComponentType::modelRenderer).get());
  EXPECT_EQ(found.lightRenderer, object->getComponent<LightRenderer>(ComponentType::lightRenderer).get());
  EXPECT_EQ(found.box, object->getComponent<BoxCollider>(ComponentType::collider).get());
}

TEST(RenderComponents, ABoxColliderSetsOnlyTheBoxField)
{
  const auto collider = std::make_shared<BoxCollider>();
  const auto found = gatherRenderComponents(*makeObject({collider}));

  EXPECT_EQ(found.box, collider.get());
  EXPECT_EQ(found.sphere, nullptr);
  EXPECT_EQ(found.capsule, nullptr);
  EXPECT_EQ(found.convexMesh, nullptr);
}

TEST(RenderComponents, ASphereColliderSetsOnlyTheSphereField)
{
  const auto collider = std::make_shared<SphereCollider>();
  const auto found = gatherRenderComponents(*makeObject({collider}));

  EXPECT_EQ(found.sphere, collider.get());
  EXPECT_EQ(found.box, nullptr);
  EXPECT_EQ(found.capsule, nullptr);
  EXPECT_EQ(found.convexMesh, nullptr);
}

TEST(RenderComponents, ACapsuleColliderSetsOnlyTheCapsuleField)
{
  const auto collider = std::make_shared<CapsuleCollider>();
  const auto found = gatherRenderComponents(*makeObject({collider}));

  EXPECT_EQ(found.capsule, collider.get());
  EXPECT_EQ(found.box, nullptr);
  EXPECT_EQ(found.sphere, nullptr);
  EXPECT_EQ(found.convexMesh, nullptr);
}

TEST(RenderComponents, AConvexMeshColliderSetsOnlyTheConvexMeshField)
{
  const auto collider = std::make_shared<ConvexMeshCollider>();
  const auto found = gatherRenderComponents(*makeObject({collider}));

  EXPECT_EQ(found.convexMesh, collider.get());
  EXPECT_EQ(found.box, nullptr);
  EXPECT_EQ(found.sphere, nullptr);
  EXPECT_EQ(found.capsule, nullptr);
}

TEST(RenderComponents, AStaticMeshColliderIsOutlinedWhenAskedOrHighlighted)
{
  const auto collider = std::make_shared<StaticMeshCollider>();
  const auto object = makeObject({collider});
  const auto found = gatherRenderComponents(*object);

  EXPECT_EQ(found.staticMesh, collider.get());
  EXPECT_EQ(found.convexMesh, nullptr);
  EXPECT_FALSE(rendersCollider(found, false));
  EXPECT_TRUE(rendersCollider(found, true));

  collider->setRenderCollider(true);
  EXPECT_TRUE(rendersCollider(found, false));

  // Other shapes are outlined by their toggle alone.
  const auto box = std::make_shared<BoxCollider>();
  const auto boxObject = makeObject({box});
  EXPECT_FALSE(rendersCollider(gatherRenderComponents(*boxObject), true));
}

TEST(RenderComponents, AnObjectWithNoComponentsYieldsAllNull)
{
  const auto empty = gatherRenderComponents(*makeObject({}));

  EXPECT_EQ(empty.transform, nullptr);
  EXPECT_EQ(empty.modelRenderer, nullptr);
  EXPECT_EQ(empty.lightRenderer, nullptr);
  EXPECT_EQ(empty.environment, nullptr);
  EXPECT_EQ(empty.box, nullptr);
  EXPECT_EQ(empty.sphere, nullptr);
  EXPECT_EQ(empty.capsule, nullptr);
  EXPECT_EQ(empty.convexMesh, nullptr);

  const auto populated = gatherRenderComponents(*makeObject({std::make_shared<Transform>()}));
  EXPECT_NE(populated.transform, nullptr);
}

TEST(RenderComponents, AnAnimatorIsGatheredAndAPreviewTakesItsPlace)
{
  const auto object = makeObject({std::make_shared<Animator>()});

  const auto authored = gatherRenderComponents(*object);
  ASSERT_NE(authored.animator, nullptr);
  EXPECT_EQ(authored.animator, object->getComponent<Animator>(ComponentType::animator).get());

  const auto previewed = std::make_shared<Animator>();
  ScenePreviewOverlay overlay;
  overlay.replace({ { object->getUUID(), previewed } });

  EXPECT_EQ(gatherRenderComponents(*object, &overlay).animator, previewed.get());
}
