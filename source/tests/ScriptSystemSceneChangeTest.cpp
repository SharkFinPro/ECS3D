#include "ScriptSystemTestFixtures.h"

#include "bindings/ScriptFaultBindings.h"
#include "scenes/SceneAsset.h"
#include "scenes/SceneCarry.h"

#include <memory>
#include <string>
#include <vector>

namespace {
  using namespace scriptSystemFixtures;

  constexpr auto fromSceneId = "88888888-8888-8888-8888-888888888888";
  constexpr auto toSceneId = "99999999-9999-9999-9999-999999999999";

  class ScriptSystemSceneChangeTest : public ScriptSystemTest {
  protected:
    std::shared_ptr<SceneAsset> from = makeSceneAsset(fromSceneId, "From", "Leaving");
    std::shared_ptr<SceneAsset> to = makeSceneAsset(toSceneId, "To", "Arriving");
    std::shared_ptr<Object> traveler = addObjectTo(*from, "Traveler", "Mover");
    std::shared_ptr<Object> stayer = addObjectTo(*from, "Stayer", "Other");

    [[nodiscard]] std::shared_ptr<SceneAsset> makeSceneAsset(const char* uuid, const char* name,
                                                             const char* script) const
    {
      auto asset = std::make_shared<SceneAsset>(uuids::uuid::from_string(uuid).value(), name, scene.componentRegistry);
      asset->addScript(std::make_shared<Script>(script));

      return asset;
    }

    static std::shared_ptr<Object> addObjectTo(const SceneAsset& target, const std::string& name,
                                               const std::string& className)
    {
      const auto object = std::make_shared<Object>(name);
      target.getObjectManager()->addObject(object);
      addScript(object, className);

      return object;
    }

    std::shared_ptr<Object> addChildTo(const std::shared_ptr<Object>& parent, const std::string& name) const
    {
      const auto child = addObjectTo(*from, name, "Other");
      from->getObjectManager()->moveObject(child, parent, false);

      return child;
    }

    void onUnloading(const std::function<void(ObjectManager&)>& handler)
    {
      state.sceneEventHook = [this, handler](const SceneEventCall& event)
      {
        if (event.event == static_cast<int>(SceneEvent::unloading))
        {
          handler(*from->getObjectManager());
        }
      };
    }

    [[nodiscard]] bool arrived(const std::shared_ptr<Object>& object) const
    {
      return to->getObjectManager()->getObjectByUUID(object->getUUID()) == object;
    }

    // What the server does to change from one scene to the other, taking the traveler.
    void changeScene()
    {
      scriptSystem.stop(*from, { traveler->getUUID() });
      const auto carried = takeCarriedObjects(*from->getObjectManager(), { traveler->getUUID() });
      from->stop();
      to->start();
      placeCarriedObjects(*to->getObjectManager(), carried);
      scriptSystem.start(*to);
    }

    void startFrom()
    {
      from->start();
      scriptSystem.start(*from);
      scriptSystem.fixedUpdate(*from, 0.02f);
    }
  };
}

TEST_F(ScriptSystemSceneChangeTest, ACarriedInstanceIsNeitherStoppedNorStartedAgain)
{
  startFrom();

  changeScene();
  const auto ticks = count(call("fixed", traveler, "Mover"));
  scriptSystem.fixedUpdate(*to, 0.02f);

  EXPECT_EQ(count(call("attach", traveler, "Mover")), 1);
  EXPECT_EQ(count(call("start", traveler, "Mover")), 1);
  EXPECT_EQ(count(call("stop", traveler, "Mover")), 0);
  EXPECT_EQ(count(call("detach", traveler, "Mover")), 0);
  EXPECT_EQ(count(call("fixed", traveler, "Mover")), ticks + 1);

  EXPECT_EQ(count(call("stop", stayer, "Other")), 1);
  EXPECT_EQ(count(call("detach", stayer, "Other")), 1);
}

TEST_F(ScriptSystemSceneChangeTest, UnloadingComesBeforeTheStopsAndLoadedAfterTheStarts)
{
  startFrom();
  state.sceneEvents.clear();

  changeScene();

  ASSERT_EQ(state.sceneEvents.size(), 2U);
  const auto& unloading = state.sceneEvents.front();
  const auto& loaded = state.sceneEvents.back();
  const auto stop = indexOf(call("stop", stayer, "Other"));
  const auto start = indexOf(describe("start", toSceneId, "Arriving"));

  EXPECT_EQ(unloading.event, static_cast<int>(SceneEvent::unloading));
  EXPECT_EQ(unloading.scene, fromSceneId);
  EXPECT_EQ(loaded.event, static_cast<int>(SceneEvent::loaded));
  EXPECT_EQ(loaded.scene, toSceneId);
  EXPECT_LE(static_cast<std::ptrdiff_t>(unloading.callsBefore), stop);
  EXPECT_LT(stop, start);
  EXPECT_GT(static_cast<std::ptrdiff_t>(loaded.callsBefore), start);
}

TEST_F(ScriptSystemSceneChangeTest, ACarriedObjectKeepsItsFaultAndAnotherLosesIts)
{
  startFrom();
  const auto report = ScriptFaultBindingsProvider::getBindings().report;
  report(id(stayer).c_str(), "Other", "fixedUpdate", "Exception: stayer");
  report(id(traveler).c_str(), "Mover", "fixedUpdate", "Exception: traveler");

  changeScene();

  ASSERT_EQ(scriptSystem.currentFaults().size(), 1U);
  EXPECT_EQ(scriptSystem.currentFaults().front().owner, traveler->getUUID());

  // The entry is still found where the index says, so a second report replaces it.
  report(id(traveler).c_str(), "Mover", "fixedUpdate", "Exception: again");
  ASSERT_EQ(scriptSystem.currentFaults().size(), 1U);
  EXPECT_EQ(scriptSystem.currentFaults().front().message, "Exception: again");
}

TEST_F(ScriptSystemSceneChangeTest, AnObjectMovedUnderACarriedOneWhileUnloadingTravelsStillRunning)
{
  startFrom();
  onUnloading([this](ObjectManager& objects) { objects.moveObject(stayer, traveler, true); });

  changeScene();

  EXPECT_TRUE(arrived(stayer));
  EXPECT_EQ(count(call("stop", stayer, "Other")), 0);
  EXPECT_EQ(count(call("start", stayer, "Other")), 1);
}

TEST_F(ScriptSystemSceneChangeTest, AnObjectMovedOutOfACarriedOneWhileUnloadingIsStoppedAndLeft)
{
  const auto child = addChildTo(traveler, "Child");
  startFrom();
  onUnloading([child](ObjectManager& objects) { objects.moveObject(child, nullptr, true); });

  changeScene();

  EXPECT_TRUE(arrived(traveler));
  EXPECT_FALSE(arrived(child));
  EXPECT_EQ(count(call("stop", child, "Other")), 1);
  EXPECT_EQ(count(call("detach", child, "Other")), 1);
}

TEST_F(ScriptSystemSceneChangeTest, ADescendantDestroyedWhileUnloadingIsStoppedAndDoesNotTravel)
{
  const auto child = addChildTo(traveler, "Child");
  const auto grandchild = addChildTo(child, "Grandchild");
  startFrom();
  onUnloading([child](ObjectManager& objects) { objects.removeObject(child); });

  changeScene();

  EXPECT_FALSE(arrived(child));
  EXPECT_EQ(count(call("stop", child, "Other")), 1);
  EXPECT_TRUE(arrived(grandchild));
  EXPECT_EQ(grandchild->getParent(), traveler);
  EXPECT_EQ(count(call("stop", grandchild, "Other")), 0);
}

TEST_F(ScriptSystemSceneChangeTest, ADescendantDestroyedByAStopIsStoppedAndDoesNotTravel)
{
  const auto first = addChildTo(traveler, "First");
  const auto second = addChildTo(traveler, "Second");
  startFrom();
  state.stopHook = [this, first, second](const std::string&, const std::string& className)
  {
    // The stayer is an object script, "Leaving" the scene script.
    if (className == "Leaving")
    {
      from->getObjectManager()->removeObject(second);
    }
    else if (!from->getObjectManager()->isMarkedForDeletion(first))
    {
      from->getObjectManager()->removeObject(first);
    }
  };

  changeScene();

  EXPECT_TRUE(arrived(traveler));
  EXPECT_FALSE(arrived(first));
  EXPECT_FALSE(arrived(second));
  EXPECT_EQ(count(call("stop", first, "Other")), 1);
  EXPECT_EQ(count(call("stop", second, "Other")), 1);
}
