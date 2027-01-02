#include <gtest/gtest.h>

#include "AnimatorClipChoices.h"
#include "TestScene.h"
#include "assets/AnimationAssets.h"
#include "assets/AssetRegistry.h"
#include "objects/Object.h"
#include "objects/ObjectManager.h"
#include "objects/components/Animator.h"
#include "objects/components/ModelRenderer.h"

#include <glm/vec3.hpp>
#include <memory>
#include <string>
#include <vector>
#include <uuid.h>

namespace {
  using animatorClipChoices::Outcome;

  const auto knight = uuids::uuid::from_string("11111111-1111-4111-8111-111111111111").value();
  const auto squire = uuids::uuid::from_string("22222222-2222-4222-8222-222222222222").value();
  const auto horse = uuids::uuid::from_string("33333333-3333-4333-8333-333333333333").value();
  const auto crate = uuids::uuid::from_string("44444444-4444-4444-8444-444444444444").value();

  AssetRecord skeletonOf(const uuids::uuid& model)
  {
    return makeSkeletonRecord(model, Skeleton::create({ Bone{ .name = "hip" } }).value());
  }

  AssetRecord clipOf(const uuids::uuid& model, const std::string& name)
  {
    const BoneTrack track{ "hip", {}, { glm::vec3(1.0f) }, {} };

    return makeClipRecord(model, { .name = name, .duration = 1.0f, .tracks = { track } });
  }

  // The knight and the horse have skeletons of their own, the squire uses the knight's and the crate has none.
  struct Rigs {
    AssetRegistry registry;
    fixtures::Scene scene = fixtures::makeScene();

    Rigs()
    {
      for (const auto& model : { knight, squire, horse, crate })
      {
        registry.registerAsset({ .uuid = model, .type = AssetType::Model,
                                 .path = "models/" + uuids::to_string(model) + ".glb" });
      }

      registry.registerAsset(skeletonOf(knight));
      registry.registerAsset(skeletonOf(horse));
      static_cast<void>(registry.setModelSkeleton(squire, skeletonOf(knight).uuid));

      for (const auto* name : { "walk", "attack" })
      {
        registry.registerAsset(clipOf(knight, name));
      }

      registry.registerAsset(clipOf(horse, "gallop"));
    }

    std::shared_ptr<Object> object(const uuids::uuid& model, const bool animated = true)
    {
      auto added = fixtures::addObject(scene, "Rigged");
      const auto renderer = std::make_shared<ModelRenderer>();
      renderer->setModelUUID(model);
      added->addComponent(renderer);

      if (animated)
      {
        added->addComponent(std::make_shared<Animator>());
      }

      return added;
    }

    [[nodiscard]] animatorClipChoices::Target target(const std::shared_ptr<Object>& owner,
                                                     const std::vector<std::shared_ptr<Object>>& selected = {}) const
    {
      std::vector<uuids::uuid> uuids;
      for (const auto& object : selected)
      {
        uuids.push_back(object->getUUID());
      }

      return animatorClipChoices::targetSkeleton(registry, owner.get(), uuids);
    }
  };

  std::vector<std::string> namesOf(const std::vector<animatorClipChoices::Choice>& choices)
  {
    std::vector<std::string> names;
    for (const auto& choice : choices)
    {
      names.push_back(choice.name);
    }

    return names;
  }
}

TEST(AnimatorClipChoices, OffersOnlyTheSkeletonsClipsSortedByTheShownName)
{
  Rigs rigs;

  const auto knightSkeleton = skeletonOf(knight).uuid;
  EXPECT_EQ(namesOf(animatorClipChoices::clipChoices(rigs.registry, knightSkeleton)),
            (std::vector<std::string>{ "attack", "walk" }));
  EXPECT_EQ(namesOf(animatorClipChoices::clipChoices(rigs.registry, skeletonOf(horse).uuid)),
            (std::vector<std::string>{ "gallop" }));

  rigs.registry.renameAsset(clipOf(knight, "attack").uuid, "zap");
  const auto renamed = animatorClipChoices::clipChoices(rigs.registry, knightSkeleton);
  EXPECT_EQ(namesOf(renamed), (std::vector<std::string>{ "walk", "zap" }));
  ASSERT_EQ(renamed.size(), 2u);
  EXPECT_EQ(renamed.back().clip, clipOf(knight, "attack").uuid);
}

TEST(AnimatorClipChoices, TakesTheSkeletonOfTheOwnersModel)
{
  Rigs rigs;

  const auto own = rigs.target(rigs.object(knight));
  EXPECT_EQ(own.outcome, Outcome::skeleton);
  EXPECT_EQ(own.skeleton, skeletonOf(knight).uuid);

  const auto shared = rigs.target(rigs.object(squire));
  EXPECT_EQ(shared.outcome, Outcome::skeleton);
  EXPECT_EQ(shared.skeleton, skeletonOf(knight).uuid);
}

TEST(AnimatorClipChoices, SaysWhyThereIsNoSkeleton)
{
  Rigs rigs;

  EXPECT_EQ(rigs.target(rigs.object(knight)).outcome, Outcome::skeleton);
  EXPECT_EQ(rigs.target(rigs.object(uuids::uuid{})).outcome, Outcome::noModel);

  const auto bare = fixtures::addObject(rigs.scene, "Bare");
  bare->addComponent(std::make_shared<Animator>());
  EXPECT_EQ(rigs.target(bare).outcome, Outcome::noModel);

  const auto boneless = rigs.target(rigs.object(crate));
  EXPECT_EQ(boneless.outcome, Outcome::noSkeleton);
  EXPECT_TRUE(boneless.skeleton.is_nil());
}

TEST(AnimatorClipChoices, ASelectionNeedsOneSkeletonForEveryAnimatedObject)
{
  Rigs rigs;
  const auto first = rigs.object(knight);
  const auto second = rigs.object(squire);
  const auto other = rigs.object(horse);
  const auto boneless = rigs.object(crate);
  const auto empty = rigs.object(uuids::uuid{});

  const auto same = rigs.target(first, { second, first });
  EXPECT_EQ(same.outcome, Outcome::skeleton);
  EXPECT_EQ(same.skeleton, skeletonOf(knight).uuid);

  const auto mixed = rigs.target(first, { first, other });
  EXPECT_EQ(mixed.outcome, Outcome::differentSkeletons);
  EXPECT_TRUE(mixed.skeleton.is_nil());

  // A missing skeleton or model is reported over a difference, in either order.
  EXPECT_EQ(rigs.target(first, { first, other, boneless }).outcome, Outcome::noSkeleton);
  EXPECT_EQ(rigs.target(first, { boneless, first }).outcome, Outcome::noSkeleton);
  EXPECT_EQ(rigs.target(first, { boneless, other, empty }).outcome, Outcome::noModel);
}

TEST(AnimatorClipChoices, ASelectedObjectWithoutAnAnimatorDoesNotCount)
{
  Rigs rigs;
  const auto first = rigs.object(knight);

  EXPECT_EQ(rigs.target(first, { first, rigs.object(horse, false), rigs.object(crate, false) }).outcome,
            Outcome::skeleton);
  EXPECT_EQ(rigs.target(first, { first, rigs.object(horse) }).outcome, Outcome::differentSkeletons);
}

TEST(AnimatorClipChoices, AnOwnerOutsideAManagerIsTheOnlyObjectEdited)
{
  Rigs rigs;
  const auto owner = std::make_shared<Object>("Prefab body");
  const auto renderer = std::make_shared<ModelRenderer>();
  renderer->setModelUUID(knight);
  owner->addComponent(renderer);

  EXPECT_EQ(rigs.target(owner, { rigs.object(horse) }).skeleton, skeletonOf(knight).uuid);
  EXPECT_EQ(rigs.target(nullptr).outcome, Outcome::noModel);
}

TEST(AnimatorClipChoices, AcceptsOnlyAClipOfTheSkeleton)
{
  const Rigs rigs;
  const auto knightSkeleton = skeletonOf(knight).uuid;
  const auto walk = clipOf(knight, "walk").uuid;

  EXPECT_TRUE(animatorClipChoices::accepts(rigs.registry, knightSkeleton, walk));
  EXPECT_FALSE(animatorClipChoices::accepts(rigs.registry, knightSkeleton, clipOf(horse, "gallop").uuid));
  EXPECT_FALSE(animatorClipChoices::accepts(rigs.registry, knightSkeleton, knightSkeleton));
  EXPECT_FALSE(animatorClipChoices::accepts(rigs.registry, knightSkeleton, knight));
  EXPECT_FALSE(animatorClipChoices::accepts(rigs.registry, knightSkeleton, uuids::uuid{}));
  EXPECT_FALSE(animatorClipChoices::accepts(rigs.registry, uuids::uuid{}, walk));
}
