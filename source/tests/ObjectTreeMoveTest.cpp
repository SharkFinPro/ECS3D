#include <gtest/gtest.h>

#include "SceneEditFixtures.h"
#include "edits/EditHistory.h"
#include "edits/RecordEdits.h"
#include <ObjectTreeMove.h>
#include <Selection.h>

#include <algorithm>
#include <cstddef>
#include <map>
#include <memory>
#include <nlohmann/json.hpp>
#include <optional>
#include <random>
#include <string>
#include <vector>

namespace {
  using objectTreeMove::Objects;
  using sceneEditFixtures::namesOf;
  using Names = std::vector<std::string>;
  // Child names by parent name, the scene root being "". Childless parents have no entry.
  using Shape = std::map<std::string, Names>;

  void appendShape(const std::string& parent, const Objects& siblings, Shape& shape)
  {
    for (const auto& object : siblings)
    {
      shape[parent].push_back(object->getName());
      appendShape(object->getName(), object->getChildren(), shape);
    }
  }

  Shape shapeOf(const fixtures::Scene& scene)
  {
    Shape shape;
    appendShape("", scene.objectManager->getObjects(), shape);
    return shape;
  }

  Objects addRoots(const fixtures::Scene& scene, const Names& names)
  {
    Objects roots;
    for (const auto& name : names)
    {
      roots.push_back(fixtures::addObject(scene, name));
    }
    return roots;
  }

  EditorSelection selectionOf(const Objects& objects)
  {
    EditorSelection selection;
    for (const auto& object : objects)
    {
      selection.addObject(object->getUUID());
    }
    return selection;
  }

  Objects movedBy(const fixtures::Scene& scene, const Objects& selected, const std::shared_ptr<Object>& dragged)
  {
    return objectTreeMove::movedObjects(selectionOf(selected), *scene.objectManager, dragged->getUUID());
  }

  void applyMove(const fixtures::Scene& scene, const std::optional<nlohmann::json>& edit)
  {
    ASSERT_TRUE(edit.has_value());
    ASSERT_EQ(replication::applySceneEdit(*scene.objectManager, *edit), replication::SceneEditResult::applied);
  }

  Objects addRandomTree(const fixtures::Scene& scene, std::mt19937& rng)
  {
    Objects all;
    for (int i = 0; i < 9; ++i)
    {
      const auto name = "O" + std::to_string(i);
      const auto parent = static_cast<std::size_t>(rng() % (all.size() + 3));
      all.push_back(parent < all.size() ? fixtures::addChildObject(scene, name, all[parent])
                                        : fixtures::addObject(scene, name));
    }
    return all;
  }

  // The obvious statement of a drop: the moved names leave every list and arrive together in parentName's, between
  // the unmoved rows above the insertion line and those below it.
  Shape expectedShape(Shape shape, const Names& moved, const std::string& parentName, const std::size_t index)
  {
    const auto isMoved = [&moved](const std::string& name) {
      return std::ranges::find(moved, name) != moved.end();
    };

    const Names target = shape[parentName];
    for (auto& entry : shape)
    {
      std::erase_if(entry.second, isMoved);
    }

    const auto above = static_cast<std::ptrdiff_t>(index) -
      std::count_if(target.begin(), target.begin() + static_cast<std::ptrdiff_t>(index), isMoved);
    auto& list = shape[parentName];
    list.insert(list.begin() + above, moved.begin(), moved.end());

    std::erase_if(shape, [](const auto& entry) { return entry.second.empty(); });
    return shape;
  }
}

TEST(ObjectTreeMove, ASelectedRowMovesTheWholeSelectionInSceneOrder)
{
  const auto scene = fixtures::makeScene();
  const auto roots = addRoots(scene, { "A", "B", "C", "D" });

  const auto moved = movedBy(scene, { roots[2], roots[0] }, roots[2]);
  EXPECT_EQ(namesOf(moved), (Names{ "A", "C" }));

  const auto alone = movedBy(scene, { roots[2], roots[0] }, roots[1]);
  EXPECT_EQ(namesOf(alone), (Names{ "B" }));
}

TEST(ObjectTreeMove, ASelectedDescendantStaysInsideItsMovedAncestor)
{
  const auto scene = fixtures::makeScene();
  const auto roots = addRoots(scene, { "A", "B", "Target" });
  const auto child = fixtures::addChildObject(scene, "Child", roots[0]);
  const auto grandchild = fixtures::addChildObject(scene, "Grandchild", child);

  const auto moved = movedBy(scene, { grandchild, roots[1], roots[0] }, grandchild);
  EXPECT_EQ(namesOf(moved), (Names{ "A", "B" }));

  ASSERT_NO_FATAL_FAILURE(applyMove(scene, objectTreeMove::moveOnto(*scene.objectManager, moved, roots[2])));
  EXPECT_EQ(shapeOf(scene), (Shape{ { "", { "Target" } }, { "Target", { "A", "B" } }, { "A", { "Child" } },
                                    { "Child", { "Grandchild" } } }));
}

TEST(ObjectTreeMove, ADropBetweenRowsGathersTheObjectsAtTheLineFromBothSides)
{
  const auto scene = fixtures::makeScene();
  const auto roots = addRoots(scene, { "A", "B", "C", "D", "E" });
  const auto moved = movedBy(scene, { roots[4], roots[0] }, roots[0]);

  ASSERT_NO_FATAL_FAILURE(applyMove(scene, objectTreeMove::moveBetween(*scene.objectManager, moved, nullptr, 2)));

  EXPECT_EQ(shapeOf(scene), (Shape{ { "", { "B", "A", "E", "C", "D" } } }));
}

TEST(ObjectTreeMove, ADropOntoTheCurrentParentPutsAllOfSeveralObjectsLast)
{
  const auto scene = fixtures::makeScene();
  const auto roots = addRoots(scene, { "A", "B", "C" });
  const auto moved = movedBy(scene, { roots[0], roots[1] }, roots[0]);

  ASSERT_NO_FATAL_FAILURE(applyMove(scene, objectTreeMove::moveOnto(*scene.objectManager, moved, nullptr)));

  EXPECT_EQ(shapeOf(scene), (Shape{ { "", { "C", "A", "B" } } }));
}

TEST(ObjectTreeMove, ADropThatChangesNothingSendsNoEdit)
{
  const auto scene = fixtures::makeScene();
  const auto roots = addRoots(scene, { "A", "B", "C" });
  const auto& manager = *scene.objectManager;
  const auto pair = movedBy(scene, { roots[0], roots[1] }, roots[0]);
  const auto single = movedBy(scene, {}, roots[1]);

  for (std::size_t index = 0; index <= 2; ++index)
  {
    EXPECT_FALSE(objectTreeMove::moveBetween(manager, pair, nullptr, index).has_value()) << index;
  }
  EXPECT_FALSE(objectTreeMove::moveBetween(manager, single, nullptr, 1).has_value());
  EXPECT_FALSE(objectTreeMove::moveBetween(manager, single, nullptr, 2).has_value());
  EXPECT_FALSE(objectTreeMove::moveOnto(manager, single, nullptr).has_value());
  EXPECT_FALSE(objectTreeMove::moveOnto(manager, movedBy(scene, { roots[1], roots[2] }, roots[1]), nullptr)
                 .has_value());

  // Control: the same objects one slot further along do move.
  EXPECT_TRUE(objectTreeMove::moveBetween(manager, pair, nullptr, 3).has_value());
  EXPECT_TRUE(objectTreeMove::moveBetween(manager, single, nullptr, 3).has_value());
}

TEST(ObjectTreeMove, ASingleObjectSendsPlainReparentAndReorderOps)
{
  const auto scene = fixtures::makeScene();
  const auto roots = addRoots(scene, { "A", "B", "C" });
  const auto moved = movedBy(scene, {}, roots[0]);
  const auto uuid = roots[0]->getUUID();
  const auto parent = roots[2]->getUUID();

  const auto onto = objectTreeMove::moveOnto(*scene.objectManager, moved, roots[2]);
  const auto between = objectTreeMove::moveBetween(*scene.objectManager, moved, nullptr, 3);

  ASSERT_TRUE(onto.has_value());
  ASSERT_TRUE(between.has_value());
  EXPECT_EQ(*onto, replication::buildReparentObject(uuid, &parent));
  EXPECT_EQ(*between, replication::buildReorderObject(uuid, nullptr, 2));
}

TEST(ObjectTreeMove, ADropInsideAnyMovedSubtreeIsRefused)
{
  const auto scene = fixtures::makeScene();
  const auto roots = addRoots(scene, { "A", "B", "C" });
  const auto child = fixtures::addChildObject(scene, "Child", roots[1]);
  const auto moved = movedBy(scene, { roots[0], roots[1] }, roots[0]);

  for (const auto& target : { roots[0], roots[1], child })
  {
    EXPECT_FALSE(objectTreeMove::accepts(moved, target)) << target->getName();
    EXPECT_FALSE(objectTreeMove::moveOnto(*scene.objectManager, moved, target).has_value());
    EXPECT_FALSE(objectTreeMove::moveBetween(*scene.objectManager, moved, target, 0).has_value());
  }

  EXPECT_TRUE(objectTreeMove::accepts(moved, nullptr));
  EXPECT_TRUE(objectTreeMove::accepts(moved, roots[2]));
  EXPECT_TRUE(objectTreeMove::moveOnto(*scene.objectManager, moved, roots[2]).has_value());
}

TEST(ObjectTreeMove, MovedObjectsKeepTheirWorldPlacement)
{
  const auto scene = fixtures::makeScene();
  const auto parent = fixtures::addObject(scene, "Parent", { 5.0f, 0.0f, 0.0f });
  const auto a = fixtures::addObject(scene, "A", { 1.0f, 2.0f, 3.0f });
  const auto b = fixtures::addObject(scene, "B", { -4.0f, 0.0f, 1.0f });
  const auto moved = movedBy(scene, { a, b }, a);

  ASSERT_NO_FATAL_FAILURE(applyMove(scene, objectTreeMove::moveOnto(*scene.objectManager, moved, parent)));

  ASSERT_EQ(a->getParent(), parent);
  ASSERT_EQ(b->getParent(), parent);
  fixtures::expectNear(fixtures::positionOf(a), { 1.0f, 2.0f, 3.0f });
  fixtures::expectNear(fixtures::positionOf(b), { -4.0f, 0.0f, 1.0f });
}

TEST(ObjectTreeMove, OneUndoRestoresEveryParentAndPosition)
{
  const auto scene = fixtures::makeScene();
  const auto roots = addRoots(scene, { "A", "B", "C", "D" });
  const auto child = fixtures::addChildObject(scene, "Child", roots[1]);
  fixtures::addChildObject(scene, "Sibling", roots[1]);
  const auto before = shapeOf(scene);
  const auto moved = movedBy(scene, { roots[2], child, roots[0] }, child);

  const auto edit = objectTreeMove::moveOnto(*scene.objectManager, moved, roots[3]);
  ASSERT_TRUE(edit.has_value());
  EXPECT_EQ(edit->at("op").get<std::string>(), "batch");

  auto commands = edits::commandsForSceneEdit(*edit, *scene.objectManager);
  ASSERT_TRUE(commands.has_value());
  edits::EditHistory history;
  history.recordBatch(std::move(*commands));

  ASSERT_NO_FATAL_FAILURE(applyMove(scene, edit));
  const Shape after{ { "", { "B", "D" } }, { "B", { "Sibling" } }, { "D", { "A", "Child", "C" } } };
  EXPECT_EQ(shapeOf(scene), after);

  ASSERT_NO_FATAL_FAILURE(applyMove(scene, history.undo(*scene.objectManager).jsonPayload));
  EXPECT_EQ(shapeOf(scene), before);

  ASSERT_NO_FATAL_FAILURE(applyMove(scene, history.redo(*scene.objectManager).jsonPayload));
  EXPECT_EQ(shapeOf(scene), after);
}

TEST(ObjectTreeMove, RandomDropsMatchTheExpectedTree)
{
  std::mt19937 rng(20260417);
  const auto below = [&rng](const std::size_t bound) { return static_cast<std::size_t>(rng() % bound); };
  int applied = 0;

  for (int round = 0; round < 300; ++round)
  {
    const auto scene = fixtures::makeScene();
    const Objects all = addRandomTree(scene, rng);

    Objects selected;
    for (const auto& object : all)
    {
      if (below(3) == 0)
      {
        selected.push_back(object);
      }
    }
    const auto moved = movedBy(scene, selected, selected.empty() ? all.front() : selected.front());

    const auto parentIndex = below(all.size() + 2);
    const auto parent = parentIndex < all.size() ? all[parentIndex] : nullptr;
    if (!objectTreeMove::accepts(moved, parent))
    {
      continue;
    }

    const auto before = shapeOf(scene);
    const std::string parentName = parent ? parent->getName() : "";
    const auto found = before.find(parentName);
    const auto index = below((found == before.end() ? 0 : found->second.size()) + 1);
    const Shape expected = expectedShape(before, namesOf(moved), parentName, index);

    const auto edit = objectTreeMove::moveBetween(*scene.objectManager, moved, parent, index);
    ASSERT_EQ(edit.has_value(), expected != before) << "round " << round;
    if (!edit.has_value())
    {
      continue;
    }

    ASSERT_NO_FATAL_FAILURE(applyMove(scene, edit)) << "round " << round;
    ASSERT_EQ(shapeOf(scene), expected) << "round " << round;
    ++applied;
  }

  EXPECT_GT(applied, 100);
}
