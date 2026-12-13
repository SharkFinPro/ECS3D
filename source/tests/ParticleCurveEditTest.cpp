#include <gtest/gtest.h>

#include <ParticleCurveEdit.h>
#include <particles/ParticleEffect.h>

#include <cmath>
#include <cstddef>
#include <initializer_list>
#include <limits>
#include <optional>
#include <vector>

namespace {
  using namespace particleCurveEdit;

  std::vector<ParticleCurveKey> twoKeyCurve()
  {
    std::vector<ParticleCurveKey> keys;
    keys.push_back({0.0f, 0.0f});
    keys.push_back({1.0f, 4.0f});

    return keys;
  }

  std::vector<ParticleCurveKey> fullCurve(const size_t count)
  {
    std::vector<ParticleCurveKey> keys;
    for (size_t i = 0; i < count; ++i)
    {
      keys.push_back({static_cast<float>(i) / 10.0f, static_cast<float>(i)});
    }

    return keys;
  }

  std::vector<ParticleColorKey> fullGradient(const size_t count)
  {
    std::vector<ParticleColorKey> keys;
    for (size_t i = 0; i < count; ++i)
    {
      keys.push_back({static_cast<float>(i) / 10.0f, glm::vec4(1.0f)});
    }

    return keys;
  }
}

TEST(ParticleCurveEdit, EmptyCurveEvaluatesToOne)
{
  const std::vector<ParticleCurveKey> keys;

  EXPECT_NEAR(evaluate(keys, 0.0f), 1.0f, 1e-6f);
  EXPECT_NEAR(evaluate(keys, 0.7f), 1.0f, 1e-6f);
}

TEST(ParticleCurveEdit, SingleKeyIsConstant)
{
  std::vector<ParticleCurveKey> keys;
  keys.push_back({0.5f, 3.0f});

  EXPECT_NEAR(evaluate(keys, 0.0f), 3.0f, 1e-6f);
  EXPECT_NEAR(evaluate(keys, 0.5f), 3.0f, 1e-6f);
  EXPECT_NEAR(evaluate(keys, 1.0f), 3.0f, 1e-6f);
}

TEST(ParticleCurveEdit, CurveClampsOutsideTheKeysAndInterpolatesBetween)
{
  std::vector<ParticleCurveKey> keys;
  keys.push_back({0.25f, 2.0f});
  keys.push_back({0.75f, 6.0f});

  EXPECT_NEAR(evaluate(keys, 0.0f), 2.0f, 1e-6f);
  EXPECT_NEAR(evaluate(keys, 1.0f), 6.0f, 1e-6f);
  EXPECT_NEAR(evaluate(keys, 0.5f), 4.0f, 1e-5f);
  EXPECT_NEAR(evaluate(keys, 0.375f), 3.0f, 1e-5f);
}

TEST(ParticleCurveEdit, EqualTimeKeysStepToTheLaterOneAtTheirTime)
{
  std::vector<ParticleCurveKey> keys;
  keys.push_back({0.0f, 0.0f});
  keys.push_back({0.5f, 2.0f});
  keys.push_back({0.5f, 8.0f});
  keys.push_back({1.0f, 8.0f});

  EXPECT_NEAR(evaluate(keys, 0.25f), 1.0f, 1e-5f);
  EXPECT_LT(evaluate(keys, 0.4999f), 2.01f);
  EXPECT_NEAR(evaluate(keys, 0.5f), 8.0f, 1e-6f);
  EXPECT_NEAR(evaluate(keys, 0.75f), 8.0f, 1e-6f);
}

TEST(ParticleCurveEdit, EmptyGradientFadesOutWhite)
{
  const std::vector<ParticleColorKey> keys;

  const glm::vec4 start = evaluate(keys, 0.0f);
  const glm::vec4 middle = evaluate(keys, 0.5f);
  const glm::vec4 end = evaluate(keys, 1.0f);

  EXPECT_NEAR(start.a, 1.0f, 1e-6f);
  EXPECT_NEAR(middle.a, 0.5f, 1e-6f);
  EXPECT_NEAR(end.a, 0.0f, 1e-6f);
  EXPECT_NEAR(middle.r, 1.0f, 1e-6f);
  EXPECT_NEAR(middle.g, 1.0f, 1e-6f);
  EXPECT_NEAR(middle.b, 1.0f, 1e-6f);
}

TEST(ParticleCurveEdit, GradientInterpolatesEveryChannel)
{
  std::vector<ParticleColorKey> keys;
  keys.push_back({0.0f, glm::vec4(0.0f, 1.0f, 2.0f, 1.0f)});
  keys.push_back({1.0f, glm::vec4(1.0f, 3.0f, 2.0f, 0.0f)});

  const glm::vec4 middle = evaluate(keys, 0.5f);

  EXPECT_NEAR(middle.r, 0.5f, 1e-6f);
  EXPECT_NEAR(middle.g, 2.0f, 1e-6f);
  EXPECT_NEAR(middle.b, 2.0f, 1e-6f);
  EXPECT_NEAR(middle.a, 0.5f, 1e-6f);
  EXPECT_NEAR(evaluate(keys, 2.0f).r, 1.0f, 1e-6f);
}

TEST(ParticleCurveEdit, AddKeyInsertsInSortedOrder)
{
  std::vector<ParticleCurveKey> keys = twoKeyCurve();

  const auto index = addKey(keys, ParticleCurveKey{0.5f, 2.0f});

  ASSERT_TRUE(index.has_value());
  EXPECT_EQ(*index, 1u);
  ASSERT_EQ(keys.size(), 3u);
  EXPECT_NEAR(keys[1].t, 0.5f, 1e-6f);
  EXPECT_NEAR(keys[1].value, 2.0f, 1e-6f);
}

TEST(ParticleCurveEdit, AddKeyPlacesEqualTimesAfterExistingKeys)
{
  std::vector<ParticleCurveKey> keys = twoKeyCurve();

  const auto index = addKey(keys, ParticleCurveKey{0.0f, 7.0f});

  ASSERT_TRUE(index.has_value());
  EXPECT_EQ(*index, 1u);
  EXPECT_NEAR(keys[0].value, 0.0f, 1e-6f);
  EXPECT_NEAR(keys[1].value, 7.0f, 1e-6f);
}

TEST(ParticleCurveEdit, AddKeyClampsTime)
{
  std::vector<ParticleCurveKey> keys;
  const float nan = std::numeric_limits<float>::quiet_NaN();

  ASSERT_TRUE(addKey(keys, ParticleCurveKey{0.5f, 1.0f}).has_value());
  EXPECT_NEAR(keys.back().t, 0.5f, 1e-6f);

  ASSERT_TRUE(addKey(keys, ParticleCurveKey{-1.0f, 1.0f}).has_value());
  EXPECT_NEAR(keys.front().t, 0.0f, 1e-6f);

  ASSERT_TRUE(addKey(keys, ParticleCurveKey{2.0f, 1.0f}).has_value());
  EXPECT_NEAR(keys.back().t, 1.0f, 1e-6f);

  const auto nanIndex = addKey(keys, ParticleCurveKey{nan, 2.0f});
  ASSERT_TRUE(nanIndex.has_value());
  EXPECT_EQ(*nanIndex, 1u);
  EXPECT_NEAR(keys[1].t, 0.0f, 1e-6f);
  EXPECT_NEAR(keys[1].value, 2.0f, 1e-6f);

  const auto infIndex = addKey(keys, ParticleCurveKey{std::numeric_limits<float>::infinity(), 3.0f});
  ASSERT_TRUE(infIndex.has_value());
  EXPECT_EQ(*infIndex, 2u);
  EXPECT_NEAR(keys[2].value, 3.0f, 1e-6f);

  ASSERT_EQ(keys.size(), 5u);
  for (const auto& key : keys)
  {
    EXPECT_TRUE(std::isfinite(key.t));
    EXPECT_GE(key.t, 0.0f);
    EXPECT_LE(key.t, 1.0f);
  }
}

TEST(ParticleCurveEdit, NonFiniteInputFallsBack)
{
  const float nan = std::numeric_limits<float>::quiet_NaN();

  ParticleCurveKey curveKey{0.5f, nan};
  clampKey(curveKey);
  EXPECT_NEAR(curveKey.value, 1.0f, 1e-6f);

  ParticleColorKey colorKey{0.5f, glm::vec4(nan, 0.25f, nan, nan)};
  clampKey(colorKey);
  EXPECT_NEAR(colorKey.color.r, 1.0f, 1e-6f);
  EXPECT_NEAR(colorKey.color.g, 0.25f, 1e-6f);
  EXPECT_NEAR(colorKey.color.b, 1.0f, 1e-6f);
  EXPECT_NEAR(colorKey.color.a, 1.0f, 1e-6f);

  // A non-finite time reads as the start, as clampTime does.
  const std::vector<ParticleCurveKey> curve = twoKeyCurve();
  EXPECT_NEAR(evaluate(curve, 1.0f), 4.0f, 1e-6f);
  EXPECT_NEAR(evaluate(curve, nan), 0.0f, 1e-6f);
  EXPECT_NEAR(evaluate(curve, std::numeric_limits<float>::infinity()), 0.0f, 1e-6f);
}

TEST(ParticleCurveEdit, AddKeyClampsValues)
{
  std::vector<ParticleCurveKey> curve;
  ASSERT_TRUE(addKey(curve, ParticleCurveKey{0.5f, 3.0f}).has_value());
  EXPECT_NEAR(curve.back().value, 3.0f, 1e-6f);

  ASSERT_TRUE(addKey(curve, ParticleCurveKey{0.6f, 500.0f}).has_value());
  EXPECT_NEAR(curve.back().value, ParticleLayer::maxOverLifeValue, 1e-6f);

  ASSERT_TRUE(addKey(curve, ParticleCurveKey{0.7f, -4.0f}).has_value());
  EXPECT_NEAR(curve.back().value, 0.0f, 1e-6f);

  std::vector<ParticleColorKey> gradient;
  ASSERT_TRUE(addKey(gradient, ParticleColorKey{0.5f, glm::vec4(0.5f, 0.25f, 0.75f, 0.5f)}).has_value());
  EXPECT_NEAR(gradient.back().color.r, 0.5f, 1e-6f);
  EXPECT_NEAR(gradient.back().color.a, 0.5f, 1e-6f);

  ASSERT_TRUE(addKey(gradient, ParticleColorKey{0.6f, glm::vec4(500.0f, 2.0f, -1.0f, 3.0f)}).has_value());
  EXPECT_NEAR(gradient.back().color.r, ParticleLayer::maxColorChannel, 1e-6f);
  EXPECT_NEAR(gradient.back().color.g, 2.0f, 1e-6f);
  EXPECT_NEAR(gradient.back().color.b, 0.0f, 1e-6f);
  EXPECT_NEAR(gradient.back().color.a, 1.0f, 1e-6f);
}

TEST(ParticleCurveEdit, AddKeyIsRefusedAtTheLimit)
{
  std::vector<ParticleCurveKey> almost = fullCurve(ParticleEffect::maxCurveKeys - 1);
  EXPECT_TRUE(addKey(almost, ParticleCurveKey{0.95f, 1.0f}).has_value());
  EXPECT_EQ(almost.size(), ParticleEffect::maxCurveKeys);

  std::vector<ParticleCurveKey> full = fullCurve(ParticleEffect::maxCurveKeys);
  const std::vector<ParticleCurveKey> before = full;
  EXPECT_FALSE(addKey(full, ParticleCurveKey{0.95f, 1.0f}).has_value());
  ASSERT_EQ(full.size(), before.size());
  for (size_t i = 0; i < full.size(); ++i)
  {
    EXPECT_NEAR(full[i].t, before[i].t, 1e-6f);
    EXPECT_NEAR(full[i].value, before[i].value, 1e-6f);
  }
}

TEST(ParticleCurveEdit, AddKeyAtKeepsTheCurveShape)
{
  std::vector<ParticleCurveKey> keys;
  keys.push_back({0.0f, 1.0f});
  keys.push_back({0.5f, 5.0f});
  keys.push_back({1.0f, 2.0f});
  const std::vector<ParticleCurveKey> before = keys;

  const auto index = addKeyAt(keys, 0.3f);

  ASSERT_TRUE(index.has_value());
  EXPECT_EQ(keys.size(), before.size() + 1);
  EXPECT_NEAR(keys[*index].value, evaluate(before, 0.3f), 1e-5f);

  for (const float t : {0.0f, 0.1f, 0.3f, 0.45f, 0.5f, 0.8f, 1.0f})
  {
    EXPECT_NEAR(evaluate(keys, t), evaluate(before, t), 1e-5f) << "t = " << t;
  }
}

TEST(ParticleCurveEdit, AddKeyAtOnAnEmptyCurveAddsOne)
{
  std::vector<ParticleCurveKey> keys;

  const auto index = addKeyAt(keys, 0.4f);

  ASSERT_TRUE(index.has_value());
  ASSERT_EQ(keys.size(), 1u);
  EXPECT_NEAR(keys[0].t, 0.4f, 1e-6f);
  EXPECT_NEAR(keys[0].value, 1.0f, 1e-6f);
}

TEST(ParticleCurveEdit, AddKeyAtOnAnEmptyGradientSeedsTheDefaults)
{
  std::vector<ParticleColorKey> keys;
  const std::vector<ParticleColorKey> implicit;

  const auto index = addKeyAt(keys, 0.25f);

  ASSERT_TRUE(index.has_value());
  ASSERT_EQ(keys.size(), 3u);
  EXPECT_NEAR(keys[0].t, 0.0f, 1e-6f);
  EXPECT_NEAR(keys[0].color.a, 1.0f, 1e-6f);
  EXPECT_NEAR(keys[2].t, 1.0f, 1e-6f);
  EXPECT_NEAR(keys[2].color.a, 0.0f, 1e-6f);
  EXPECT_EQ(*index, 1u);

  for (const float t : {0.0f, 0.1f, 0.25f, 0.6f, 1.0f})
  {
    const glm::vec4 now = evaluate(keys, t);
    const glm::vec4 then = evaluate(implicit, t);
    EXPECT_NEAR(now.r, then.r, 1e-5f) << "t = " << t;
    EXPECT_NEAR(now.a, then.a, 1e-5f) << "t = " << t;
  }
}

TEST(ParticleCurveEdit, AddKeyAtIsRefusedAtTheLimit)
{
  std::vector<ParticleCurveKey> almost = fullCurve(ParticleEffect::maxCurveKeys - 1);
  EXPECT_TRUE(addKeyAt(almost, 0.95f).has_value());

  std::vector<ParticleCurveKey> curve = fullCurve(ParticleEffect::maxCurveKeys);
  EXPECT_FALSE(addKeyAt(curve, 0.95f).has_value());
  EXPECT_EQ(curve.size(), ParticleEffect::maxCurveKeys);

  std::vector<ParticleColorKey> gradient = fullGradient(ParticleEffect::maxCurveKeys);
  EXPECT_FALSE(addKeyAt(gradient, 0.95f).has_value());
  EXPECT_EQ(gradient.size(), ParticleEffect::maxCurveKeys);
}

TEST(ParticleCurveEdit, MovingAKeyPastANeighborReordersAndTracksIt)
{
  std::vector<ParticleCurveKey> keys;
  keys.push_back({0.0f, 1.0f});
  keys.push_back({0.4f, 2.0f});
  keys.push_back({0.8f, 3.0f});

  const size_t index = moveKey(keys, 0, 0.6f);

  EXPECT_EQ(index, 1u);
  EXPECT_NEAR(keys[index].value, 1.0f, 1e-6f);
  EXPECT_NEAR(keys[index].t, 0.6f, 1e-6f);
  EXPECT_NEAR(keys[0].value, 2.0f, 1e-6f);
  EXPECT_NEAR(keys[2].value, 3.0f, 1e-6f);

  const size_t back = moveKey(keys, index, 0.1f);

  EXPECT_EQ(back, 0u);
  EXPECT_NEAR(keys[back].value, 1.0f, 1e-6f);
}

TEST(ParticleCurveEdit, MovingAKeyOntoANeighborsTimeStaysOnItsSide)
{
  std::vector<ParticleCurveKey> keys;
  keys.push_back({0.2f, 1.0f});
  keys.push_back({0.6f, 2.0f});

  EXPECT_EQ(moveKey(keys, 0, 0.6f), 1u);

  keys[0].t = 0.2f;
  keys[1].t = 0.6f;
  EXPECT_EQ(moveKey(keys, 1, 0.2f), 0u);
}

TEST(ParticleCurveEdit, MoveKeyClampsTime)
{
  std::vector<ParticleCurveKey> keys = twoKeyCurve();

  const size_t high = moveKey(keys, 0, 5.0f);
  EXPECT_NEAR(keys[high].t, 1.0f, 1e-6f);

  const size_t low = moveKey(keys, high, -5.0f);
  EXPECT_NEAR(keys[low].t, 0.0f, 1e-6f);

  const float nan = std::numeric_limits<float>::quiet_NaN();
  const float before = keys[low].t;
  EXPECT_EQ(moveKey(keys, low, nan), low);
  EXPECT_NEAR(keys[low].t, before, 1e-6f);
}

TEST(ParticleCurveEdit, MoveKeyWithABadIndexChangesNothing)
{
  std::vector<ParticleCurveKey> keys = twoKeyCurve();

  EXPECT_EQ(moveKey(keys, 2, 0.5f), 2u);
  ASSERT_EQ(keys.size(), 2u);
  EXPECT_NEAR(keys[0].t, 0.0f, 1e-6f);
  EXPECT_NEAR(keys[1].t, 1.0f, 1e-6f);

  EXPECT_EQ(moveKey(keys, 0, 0.5f), 0u);
  EXPECT_NEAR(keys[0].t, 0.5f, 1e-6f);
}

TEST(ParticleCurveEdit, MovingAKeyToItsOwnTimeKeepsItsPlace)
{
  std::vector<ParticleCurveKey> keys;
  keys.push_back({0.5f, 1.0f});
  keys.push_back({0.5f, 3.0f});

  EXPECT_EQ(moveKey(keys, 0, 0.5f), 0u);
  ASSERT_EQ(keys.size(), 2u);
  EXPECT_NEAR(keys[0].value, 1.0f, 1e-6f);
  EXPECT_NEAR(keys[1].value, 3.0f, 1e-6f);
  EXPECT_NEAR(evaluate(keys, 0.5f), 3.0f, 1e-6f);

  EXPECT_EQ(moveKey(keys, 0, 0.6f), 1u);
  EXPECT_NEAR(keys[1].value, 1.0f, 1e-6f);
}

TEST(ParticleCurveEdit, RemoveKeyRemovesTheRightOne)
{
  std::vector<ParticleCurveKey> keys;
  keys.push_back({0.0f, 1.0f});
  keys.push_back({0.5f, 2.0f});
  keys.push_back({1.0f, 3.0f});

  EXPECT_TRUE(removeKey(keys, 1));

  ASSERT_EQ(keys.size(), 2u);
  EXPECT_NEAR(keys[0].value, 1.0f, 1e-6f);
  EXPECT_NEAR(keys[1].value, 3.0f, 1e-6f);
}

TEST(ParticleCurveEdit, RemoveKeyOutOfRangeChangesNothing)
{
  std::vector<ParticleCurveKey> keys = twoKeyCurve();

  EXPECT_FALSE(removeKey(keys, 2));
  EXPECT_EQ(keys.size(), 2u);

  EXPECT_TRUE(removeKey(keys, 1));
  EXPECT_EQ(keys.size(), 1u);
}
