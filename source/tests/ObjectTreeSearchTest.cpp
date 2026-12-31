#include <gtest/gtest.h>

#include "ObjectManagerFixtures.h"
#include <ObjectTreeSearch.h>

#include <memory>
#include <vector>
#include <uuid.h>

namespace {
  using objectTreeSearch::ObjectTreeSearch;

  class ObjectTreeSearchTest : public testing::Test {
  protected:
    void search(const char* query)
    {
      m_search.setQuery(query);
      m_search.update(m_scene.objectManager->getObjects());
    }

    [[nodiscard]] bool shown(const std::shared_ptr<Object>& object) const
    {
      return m_search.isShown(object->getUUID());
    }

    [[nodiscard]] bool match(const std::shared_ptr<Object>& object) const
    {
      return m_search.isMatch(object->getUUID());
    }

    objectManagerFixtures::Scene m_scene = objectManagerFixtures::makeScene();
    std::shared_ptr<Object> m_world = objectManagerFixtures::addObject(m_scene, "World");
    std::shared_ptr<Object> m_house = objectManagerFixtures::addChildObject(m_scene, "House", m_world);
    std::shared_ptr<Object> m_door = objectManagerFixtures::addChildObject(m_scene, "Front Door", m_house);
    std::shared_ptr<Object> m_knob = objectManagerFixtures::addChildObject(m_scene, "Knob", m_door);
    std::shared_ptr<Object> m_window = objectManagerFixtures::addChildObject(m_scene, "Window", m_house);
    std::shared_ptr<Object> m_tree = objectManagerFixtures::addObject(m_scene, "Tree");
    ObjectTreeSearch m_search;
  };
}

TEST_F(ObjectTreeSearchTest, MatchesASubstringInEitherCase)
{
  search("oNt Do");

  EXPECT_TRUE(match(m_door));
  EXPECT_FALSE(match(m_window));

  search("tREE");

  EXPECT_TRUE(match(m_tree));
  EXPECT_FALSE(match(m_door));
}

TEST_F(ObjectTreeSearchTest, TheQueryIsTrimmed)
{
  EXPECT_TRUE(m_search.setQuery("  door\t "));
  EXPECT_FALSE(m_search.setQuery("door"));
  m_search.update(m_scene.objectManager->getObjects());

  EXPECT_TRUE(match(m_door));
}

TEST_F(ObjectTreeSearchTest, ABlankQueryIsNoSearch)
{
  EXPECT_FALSE(m_search.setQuery(" \t  "));
  EXPECT_FALSE(m_search.active());
  search("door");
  EXPECT_TRUE(m_search.active());
  EXPECT_TRUE(m_search.anyShown());

  search("   ");

  EXPECT_FALSE(m_search.active());
  EXPECT_FALSE(m_search.anyShown());
}

TEST_F(ObjectTreeSearchTest, ANestedMatchShowsItsAncestorsOnly)
{
  search("door");

  EXPECT_TRUE(shown(m_world));
  EXPECT_TRUE(shown(m_house));
  EXPECT_TRUE(shown(m_door));
  EXPECT_FALSE(match(m_house));
  EXPECT_FALSE(shown(m_knob));
  EXPECT_FALSE(shown(m_window));
  EXPECT_FALSE(shown(m_tree));
}

TEST_F(ObjectTreeSearchTest, AMatchingParentAndChildAreBothMatches)
{
  m_knob->setName("Door Knob");
  search("door");

  EXPECT_TRUE(match(m_door));
  EXPECT_TRUE(match(m_knob));
  EXPECT_TRUE(shown(m_house));
  EXPECT_FALSE(shown(m_window));
}

TEST_F(ObjectTreeSearchTest, NothingMatchingShowsNothing)
{
  search("door");
  ASSERT_TRUE(m_search.anyShown());

  search("castle");

  EXPECT_TRUE(m_search.active());
  EXPECT_FALSE(m_search.anyShown());
  EXPECT_FALSE(shown(m_world));
}

TEST_F(ObjectTreeSearchTest, AnUpdateSeesARename)
{
  search("shed");
  ASSERT_FALSE(m_search.anyShown());

  m_tree->setName("Shed");
  m_search.update(m_scene.objectManager->getObjects());

  EXPECT_TRUE(match(m_tree));
}

TEST_F(ObjectTreeSearchTest, AncestorsRunFromTheParentToTheRoot)
{
  EXPECT_TRUE(objectTreeSearch::ancestorsOf(m_world).empty());
  EXPECT_EQ(objectTreeSearch::ancestorsOf(m_knob),
            (std::vector<uuids::uuid>{ m_door->getUUID(), m_house->getUUID(), m_world->getUUID() }));
}
