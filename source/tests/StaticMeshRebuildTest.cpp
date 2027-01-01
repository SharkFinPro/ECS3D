#include <gtest/gtest.h>

#include "AddComponentOffer.h"
#include "Replication.h"
#include "TestScene.h"
#include "components/StaticMeshRebuild.h"
#include "edits/EditCommand.h"
#include "edits/RecordEdits.h"
#include "objects/Object.h"
#include "objects/ObjectManager.h"
#include "objects/components/ModelRenderer.h"
#include "objects/components/collisions/StaticMeshCollider.h"

#include <glm/vec3.hpp>
#include <nlohmann/json.hpp>
#include <algorithm>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace {
  const uuids::uuid sourceModel = *uuids::uuid::from_string("12345678-1234-1234-1234-123456789abc");
  const uuids::uuid otherModel = *uuids::uuid::from_string("87654321-4321-4321-4321-cba987654321");

  ModelShape quad(const float half)
  {
    return { { { -half, 0, -half }, { half, 0, -half }, { half, 0, half }, { -half, 0, half } },
             { 0, 2, 1, 0, 3, 2 } };
  }

  ModelShapeReader readerOf(std::optional<ModelShape> shape)
  {
    return [shape = std::move(shape)](const uuids::uuid&) { return shape; };
  }

  std::shared_ptr<Object> objectWithModel(const fixtures::Scene& scene)
  {
    auto object = fixtures::addObject(scene, "Room");
    auto renderer = std::make_shared<ModelRenderer>();
    renderer->setModelUUID(sourceModel);
    object->addComponent(renderer);

    return object;
  }

  std::shared_ptr<StaticMeshCollider> staticMeshOf(const std::shared_ptr<Object>& object)
  {
    return std::dynamic_pointer_cast<StaticMeshCollider>(object->getComponent<Collider>(ComponentType::collider));
  }
}

TEST(StaticMeshRebuild, BuildsTheMeshAndReportsOnlyChanges)
{
  StaticMeshCollider collider;

  const auto first = rebuildStaticMesh(collider, quad(2.0f), sourceModel);
  EXPECT_TRUE(first.changed);
  EXPECT_TRUE(first.problem.empty());
  ASSERT_NE(collider.getMesh(), nullptr);
  EXPECT_EQ(collider.getMesh()->triangleCount(), 2u);
  EXPECT_EQ(collider.getSourceModel(), sourceModel);

  EXPECT_FALSE(rebuildStaticMesh(collider, quad(2.0f), sourceModel).changed);
  EXPECT_TRUE(rebuildStaticMesh(collider, quad(2.0f), sourceModel, true).changed);
  EXPECT_TRUE(rebuildStaticMesh(collider, quad(3.0f), sourceModel).changed);
  EXPECT_TRUE(rebuildStaticMesh(collider, quad(3.0f), otherModel).changed);
}

TEST(StaticMeshRebuild, AModelThatGivesNoMeshSaysWhyAndChangesNothing)
{
  StaticMeshCollider collider;
  ASSERT_TRUE(rebuildStaticMesh(collider, quad(2.0f), sourceModel).changed);
  const auto mesh = collider.getMesh();

  ModelShape tooMany = quad(1.0f);
  tooMany.indices.resize(3 * (maxTriangleMeshTriangles + 1), 0);
  const ModelShape noTriangles{ quad(1.0f).positions, {} };

  for (const std::optional<ModelShape>& shape : { std::optional<ModelShape>(tooMany),
                                                  std::optional<ModelShape>(noTriangles),
                                                  std::optional<ModelShape>() })
  {
    const auto build = rebuildStaticMesh(collider, shape, otherModel, true);

    EXPECT_FALSE(build.changed);
    EXPECT_FALSE(build.problem.empty());
    EXPECT_EQ(collider.getMesh(), mesh);
    EXPECT_EQ(collider.getSourceModel(), sourceModel);
  }
}

TEST(StaticMeshRebuild, VerticesAtOnePositionAreOne)
{
  // The quad with a vertex for every corner, one of them at -0, and more unused ones than the limit allows.
  ModelShape soup{ { { -1, 0, -1 }, { 1, 0, 1 }, { 1, 0, -1 }, { -1.0f, -0.0f, -1 }, { -1, 0, 1 }, { 1, 0, 1 } },
                   { 0, 1, 2, 3, 4, 5 } };
  soup.positions.resize(maxTriangleMeshVertices + 1, glm::vec3(9.0f));

  StaticMeshCollider collider;
  EXPECT_TRUE(rebuildStaticMesh(collider, soup, sourceModel).problem.empty());
  ASSERT_NE(collider.getMesh(), nullptr);
  EXPECT_EQ(collider.getMesh()->positions().size(), 4u);
  EXPECT_EQ(collider.getMesh()->indices(), (std::vector<uint32_t>{ 0, 1, 2, 0, 3, 1 }));

  const ModelShape broken{ quad(1.0f).positions, { 0, 1, 7 } };
  EXPECT_EQ(weldModelShape(broken).indices, broken.indices);
}

TEST(StaticMeshRebuild, TheLimitCountsVerticesAndTriangles)
{
  EXPECT_TRUE(staticMeshProblem(ModelSize{ maxTriangleMeshVertices, maxTriangleMeshTriangles }).empty());
  EXPECT_NE(staticMeshProblem(ModelSize{ maxTriangleMeshVertices + 1, 1 }).find("over the limit"), std::string::npos);
  EXPECT_NE(staticMeshProblem(ModelSize{ 3, maxTriangleMeshTriangles + 1 }).find("over the limit"),
            std::string::npos);
  EXPECT_NE(staticMeshProblem(std::nullopt).find("not loaded"), std::string::npos);
}

TEST(StaticMeshRebuild, ARefusalStaysWhileItsColliderIsDrawnAndNamesTheModel)
{
  const uuids::uuid object = otherModel;
  RebuildRefusal refusal;
  const auto drawnAndRefused = [&refusal, &object] {
    refusal.drawn(object, 1, 10);
    refusal.set(sourceModel, "Too big.");
  };

  drawnAndRefused();
  refusal.drawn(object, 1, 11);
  EXPECT_EQ(refusal.model(), sourceModel);
  EXPECT_EQ(refusal.text("bumps.obj"), "Could not use bumps.obj. Too big.");

  // Another object, another selection of the same one, or a frame on which it was not drawn.
  refusal.drawn(sourceModel, 1, 12);
  EXPECT_TRUE(refusal.problem().empty());

  drawnAndRefused();
  refusal.drawn(object, 2, 11);
  EXPECT_TRUE(refusal.problem().empty());

  drawnAndRefused();
  refusal.drawn(object, 1, 13);
  EXPECT_TRUE(refusal.problem().empty());

  drawnAndRefused();
  refusal.set(sourceModel, {});
  EXPECT_TRUE(refusal.problem().empty());
}

TEST(StaticMeshRebuild, AddingToAnObjectWithAModelIsOneEditThatUndoesAndRedoes)
{
  const auto scene = fixtures::makeScene();
  const auto object = objectWithModel(scene);

  const auto add = buildAddComponentEdit(*object, "StaticMesh", readerOf(quad(2.0f)));
  const auto command = edits::commandForSceneEdit(add, *scene.objectManager);
  ASSERT_TRUE(command.has_value());

  ASSERT_EQ(replication::applySceneEdit(*scene.objectManager, add), replication::SceneEditResult::applied);
  ASSERT_NE(staticMeshOf(object), nullptr);
  const auto added = staticMeshOf(object)->serialize();
  ASSERT_NE(staticMeshOf(object)->getMesh(), nullptr);
  EXPECT_EQ(staticMeshOf(object)->getSourceModel(), sourceModel);

  ASSERT_EQ(replication::applySceneEdit(*scene.objectManager, command->buildUndoJSON(*scene.objectManager)),
            replication::SceneEditResult::applied);
  ASSERT_EQ(staticMeshOf(object), nullptr);

  ASSERT_EQ(replication::applySceneEdit(*scene.objectManager, command->buildRedoJSON(*scene.objectManager)),
            replication::SceneEditResult::applied);
  ASSERT_NE(staticMeshOf(object), nullptr);
  EXPECT_EQ(staticMeshOf(object)->serialize(), added);

  // The model is a reference of the step, as it is of a removal.
  const auto targets = command->targets();
  EXPECT_TRUE(std::ranges::any_of(targets, [](const auto& target) { return target.uuid == sourceModel; }));
}

TEST(StaticMeshRebuild, AModelThatGivesNoMeshIsStillRecordedOnTheAddedCollider)
{
  const auto scene = fixtures::makeScene();
  const auto object = objectWithModel(scene);

  const auto add = buildAddComponentEdit(*object, "StaticMesh", readerOf(std::nullopt));

  ASSERT_EQ(replication::applySceneEdit(*scene.objectManager, add), replication::SceneEditResult::applied);
  ASSERT_NE(staticMeshOf(object), nullptr);
  EXPECT_EQ(staticMeshOf(object)->getMesh(), nullptr);
  EXPECT_EQ(staticMeshOf(object)->getSourceModel(), sourceModel);
}

TEST(StaticMeshRebuild, OnlyAStaticMeshOnAnObjectWithAModelCarriesData)
{
  const auto scene = fixtures::makeScene();
  const auto object = objectWithModel(scene);
  const auto bare = fixtures::addObject(scene, "Bare");
  const auto read = readerOf(quad(2.0f));

  EXPECT_TRUE(buildAddComponentEdit(*object, "StaticMesh", read).contains("data"));
  EXPECT_FALSE(buildAddComponentEdit(*object, "ConvexMesh", read).contains("data"));
  EXPECT_FALSE(buildAddComponentEdit(*bare, "StaticMesh", read).contains("data"));
}

TEST(StaticMeshRebuild, AddComponentOffersItUntilTheObjectHasACollider)
{
  const auto scene = fixtures::makeScene();
  const auto object = objectWithModel(scene);
  const auto entry = std::ranges::find(addComponentOffer::entries, std::string("StaticMesh"),
                                       [](const addComponentOffer::Entry& e) { return std::string(e.key); });
  ASSERT_NE(entry, addComponentOffer::entries.end());
  EXPECT_STREQ(entry->label, "Static Mesh Collider");
  EXPECT_TRUE(addComponentOffer::isOffered(*object, *entry));

  ASSERT_EQ(replication::applySceneEdit(*scene.objectManager,
                                        buildAddComponentEdit(*object, "StaticMesh", readerOf(quad(1.0f)))),
            replication::SceneEditResult::applied);
  EXPECT_FALSE(addComponentOffer::isOffered(*object, *entry));
}
