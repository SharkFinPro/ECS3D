#include <gtest/gtest.h>

#include "AnimatorPreview.h"
#include "TestScene.h"
#include "assets/AssetRegistry.h"
#include "components/AnimatorPreviewControls.h"
#include "objects/Object.h"
#include "objects/ObjectManager.h"
#include "objects/components/ModelRenderer.h"

#include <Protocol.h>
#include <nlohmann/json.hpp>
#include <imgui.h>
#include <imgui_internal.h>

#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>
#include <uuid.h>

namespace {
  const auto model = uuids::uuid::from_string("11111111-1111-4111-8111-111111111111").value();
  const auto nobody = uuids::uuid::from_string("99999999-9999-4999-8999-999999999999").value();

  // One object with a model whose one bone a two second clip moves.
  struct PreviewStage {
    AssetRegistry registry;
    fixtures::Scene scene = fixtures::makeScene();
    std::shared_ptr<Object> object = fixtures::addObject(scene, "Rigged");
    std::shared_ptr<Animator> animator = std::make_shared<Animator>();
    std::shared_ptr<ModelRenderer> renderer = std::make_shared<ModelRenderer>();
    uuids::uuid walk;
    uuids::uuid run;
    AnimatorPreview preview;
    bool stopped = true;
    std::optional<uuids::uuid> selected;

    PreviewStage()
    {
      registry.registerAsset({ .uuid = model, .type = AssetType::Model, .path = "models/rig.glb" });
      registry.registerAsset(makeSkeletonRecord(model, Skeleton::create({ Bone{ .name = "hip" } }).value()));
      walk = add("walk");
      run = add("run");
      renderer->setModelUUID(model);
      object->addComponent(renderer);
      animator->setClip(walk);
      object->addComponent(animator);
      selected = object->getUUID();
    }

    uuids::uuid add(const std::string& name)
    {
      const BoneTrack track{ .bone = "hip", .translations = { glm::vec3(0.0f), glm::vec3(2.0f, 0.0f, 0.0f) } };
      const auto record = makeClipRecord(model, { .name = name, .duration = 2.0f, .sampleRate = 0.5f,
                                                  .tracks = { track } });
      registry.registerAsset(record);

      return record.uuid;
    }

    void update(const float deltaSeconds = 0.0f)
    {
      preview.update(AnimatorPreview::factsFor(registry, *scene.objectManager, selected, stopped), deltaSeconds);
    }

    // A second object that can be previewed just as well.
    uuids::uuid twin()
    {
      const auto other = fixtures::addObject(scene, "Twin");
      const auto model3d = std::make_shared<ModelRenderer>();
      model3d->setModelUUID(model);
      other->addComponent(model3d);
      const auto playing = std::make_shared<Animator>();
      playing->setClip(walk);
      other->addComponent(playing);

      return other->getUUID();
    }

    void play()
    {
      update();
      preview.play();
    }
  };

  // Drives the real controls in a window, disabled as the read-only Inspector disables it.
  class AnimatorPreviewControlsTest : public testing::Test {
  protected:
    void SetUp() override
    {
      m_context = ImGui::CreateContext();
      ImGuiIO& io = ImGui::GetIO();
      io.IniFilename = nullptr;
      io.LogFilename = nullptr;
      io.DisplaySize = ImVec2(800.0f, 800.0f);
      io.DeltaTime = 1.0f / 60.0f;
      io.BackendFlags |= ImGuiBackendFlags_RendererHasTextures;
      m_stage.update();
    }

    void TearDown() override { ImGui::DestroyContext(m_context); }

    void renderFrame()
    {
      ImGui::NewFrame();
      ImGui::SetNextWindowPos(ImVec2(0.0f, 0.0f), ImGuiCond_Always);
      ImGui::SetNextWindowSize(ImVec2(400.0f, 300.0f), ImGuiCond_Always);
      ImGui::Begin("Inspector");
      ImGui::BeginDisabled(true);
      drawAnimatorPreviewControls(m_stage.preview, m_owner, m_selection);
      ImGui::EndDisabled();
      ImGui::End();
      ImGui::Render();
    }

    ImGuiID widget(const char* name)
    {
      renderFrame();

      return ImHashStr(name, 0, ImGui::FindWindowByName("Inspector")->ID);
    }

    ImGuiID timeSlider() { return ImHashStr("##slider", 0, widget("Preview Time")); }

    bool isOver(const ImGuiID id, const float x, const float y)
    {
      ImGui::GetIO().AddMousePosEvent(x, y);
      renderFrame();
      renderFrame();

      return m_context->HoveredId == id;
    }

    // Leaves the mouse on the widget's left edge. False when it is not drawn.
    bool hover(const ImGuiID id)
    {
      for (float y = 0.0f; y < 300.0f; y += 6.0f)
      {
        for (float x = 10.0f; x < 400.0f; x += 16.0f)
        {
          if (isOver(id, x, y))
          {
            while (isOver(id, x - 1.0f, y))
            {
              x -= 1.0f;
            }

            return isOver(id, x, y);
          }
        }
      }

      return false;
    }

    bool click(const ImGuiID id)
    {
      if (!hover(id))
      {
        return false;
      }

      ImGui::GetIO().AddMouseButtonEvent(ImGuiMouseButton_Left, true);
      renderFrame();
      ImGui::GetIO().AddMouseButtonEvent(ImGuiMouseButton_Left, false);
      renderFrame();

      return true;
    }

    bool click(const char* name) { return click(widget(name)); }

    bool disabled(const ImGuiID id)
    {
      EXPECT_TRUE(hover(id));

      return m_context->HoveredIdIsDisabled;
    }

    PreviewStage m_stage;
    const Object* m_owner = m_stage.object.get();
    std::vector<uuids::uuid> m_selection;
    ImGuiContext* m_context = nullptr;
  };
}

TEST(AnimatorPreview, ShowsNothingUntilPlayedThenAdvancesAtTheAuthoredSpeed)
{
  PreviewStage stage;
  stage.animator->setSpeed(2.0f);
  stage.update(1.0f);
  EXPECT_FALSE(stage.preview.active());
  EXPECT_FALSE(stage.preview.shown().has_value());

  stage.preview.play();
  stage.update(0.25f);
  EXPECT_FLOAT_EQ(stage.preview.seconds(), 0.5f);
  ASSERT_TRUE(stage.preview.shown().has_value());
  EXPECT_EQ(stage.preview.shown()->object, stage.object->getUUID());
  EXPECT_EQ(stage.preview.shown()->clip.clip, stage.walk);
  EXPECT_FLOAT_EQ(stage.preview.shown()->clip.phase, 0.25f);

  stage.preview.toggle();
  stage.update(0.25f);
  EXPECT_FLOAT_EQ(stage.preview.seconds(), 0.5f);
  EXPECT_TRUE(stage.preview.active());

  stage.preview.stop();
  EXPECT_FALSE(stage.preview.shown().has_value());
  EXPECT_FLOAT_EQ(stage.preview.seconds(), 0.0f);
}

TEST(AnimatorPreview, AScrubPausesAndShows)
{
  PreviewStage stage;
  stage.update();
  stage.preview.scrub(1.5f);
  stage.update(1.0f);

  EXPECT_FALSE(stage.preview.playing());
  ASSERT_TRUE(stage.preview.shown().has_value());
  EXPECT_FLOAT_EQ(stage.preview.shown()->clip.phase, 0.75f);
}

TEST(AnimatorPreview, FollowsLoopAndABackwardSpeed)
{
  PreviewStage stage;
  stage.play();
  stage.update(2.5f);
  EXPECT_FLOAT_EQ(stage.preview.seconds(), 0.5f);

  stage.animator->setLoop(false);
  stage.update(5.0f);
  EXPECT_FLOAT_EQ(stage.preview.seconds(), 2.0f);
  EXPECT_FALSE(stage.preview.playing());

  stage.preview.stop();
  stage.animator->setSpeed(-1.0f);
  stage.play();
  EXPECT_FLOAT_EQ(stage.preview.seconds(), 2.0f);
  stage.update(0.5f);
  EXPECT_FLOAT_EQ(stage.preview.seconds(), 1.5f);
}

TEST(AnimatorPreview, AnotherClipStartsOverAndKeepsPlaying)
{
  PreviewStage stage;
  stage.play();
  stage.update(0.5f);

  stage.animator->setClip(stage.run);
  stage.update(0.25f);

  EXPECT_TRUE(stage.preview.playing());
  EXPECT_FLOAT_EQ(stage.preview.seconds(), 0.25f);
  EXPECT_EQ(stage.preview.shown()->clip.clip, stage.run);
}

TEST(AnimatorPreview, EndsWhenItsObjectOrClipCannotBeShown)
{
  const std::vector<void (*)(PreviewStage&)> losses{
    [](PreviewStage& stage) { stage.selected = std::nullopt; },
    [](PreviewStage& stage) { stage.selected = fixtures::addObject(stage.scene, "Other")->getUUID(); },
    [](PreviewStage& stage) { stage.selected = nobody; },
    [](PreviewStage& stage) { stage.selected = stage.twin(); },
    [](PreviewStage& stage) { stage.animator->setClip({}); },
    [](PreviewStage& stage) { stage.animator->setClip(nobody); },
    [](PreviewStage& stage) { stage.renderer->setModelUUID(nobody); },
    [](PreviewStage& stage) { stage.stopped = false; }
  };

  for (std::size_t i = 0; i < losses.size(); ++i)
  {
    SCOPED_TRACE(i);
    PreviewStage stage;
    stage.play();
    stage.update(0.5f);
    ASSERT_TRUE(stage.preview.shown().has_value());

    losses[i](stage);
    stage.update(0.5f);

    EXPECT_FALSE(stage.preview.shown().has_value());
    EXPECT_FALSE(stage.preview.playing());
    EXPECT_FLOAT_EQ(stage.preview.seconds(), 0.0f);
  }
}

TEST(AnimatorPreview, StoppingTheSceneDoesNotBringItBack)
{
  PreviewStage stage;
  stage.play();

  stage.stopped = false;
  stage.update();
  stage.preview.play();
  stage.preview.scrub(1.0f);
  EXPECT_FALSE(stage.preview.active());
  EXPECT_NE(stage.preview.blockedReason(), nullptr);

  stage.stopped = true;
  stage.update(0.5f);
  EXPECT_FALSE(stage.preview.active());
  EXPECT_EQ(stage.preview.blockedReason(), nullptr);
}

TEST(AnimatorPreview, ResetForgetsTheTargetAndWhatItShowed)
{
  PreviewStage stage;
  stage.play();
  stage.update(0.5f);
  ASSERT_TRUE(stage.preview.shown().has_value());

  stage.preview.reset();

  EXPECT_FALSE(stage.preview.shown().has_value());
  EXPECT_FALSE(stage.preview.target().has_value());
  EXPECT_FLOAT_EQ(stage.preview.seconds(), 0.0f);
  stage.update(0.5f);
  EXPECT_FALSE(stage.preview.active());
}

TEST(AnimatorPreview, PosesOnlyItsObjectAndWritesNothingToTheScene)
{
  PreviewStage stage;
  const auto fields = stage.animator->serialize();
  const auto object = stage.object->serialize();
  const auto packed = [&stage] {
    net::Message component(net::MessageType::undefined);
    stage.animator->pack(component);
    net::Message whole(net::MessageType::undefined);
    stage.object->pack(whole);

    return std::pair(std::vector<uint8_t>(component.bytes().begin(), component.bytes().end()),
                     std::vector<uint8_t>(whole.bytes().begin(), whole.bytes().end()));
  };
  const auto bytes = packed();

  stage.play();
  stage.update(1.0f);

  const std::vector<vke::RigBone> bones{ { .name = "hip", .parent = -1, .rest = {} } };
  const auto rig = matchRigSkeleton(stage.registry.skeleton(stage.registry.animationClip(stage.walk)->skeleton),
                                    bones);
  ClipBindings bindings;
  const auto posedAt = [&](const uuids::uuid& owner) {
    RigPlayback playback;
    playback.update(frameFor({}, stage.preview.shown(), owner), stage.animator.get(), stage.registry, bindings, rig,
                    bones);

    return playback.pose()[0].translation.x;
  };

  EXPECT_NEAR(posedAt(stage.object->getUUID()), 1.0f, 1e-4f);
  EXPECT_NEAR(posedAt(nobody), 0.0f, 1e-4f);
  EXPECT_EQ(stage.animator->serialize(), fields);
  EXPECT_EQ(stage.object->serialize(), object);
  EXPECT_EQ(packed(), bytes);
}

TEST_F(AnimatorPreviewControlsTest, WorkInAReadOnlyInspectorWhileTheSceneIsStopped)
{
  ASSERT_TRUE(click("###previewPlay"));
  EXPECT_TRUE(m_stage.preview.playing());

  ASSERT_TRUE(click("###previewStop"));
  EXPECT_FALSE(m_stage.preview.active());

  for (const bool stopped : { false, true })
  {
    SCOPED_TRACE(stopped);
    m_stage.stopped = stopped;
    m_stage.update();
    EXPECT_EQ(disabled(widget("###previewPlay")), !stopped);
    EXPECT_EQ(disabled(widget("###previewStop")), !stopped);
    EXPECT_EQ(disabled(timeSlider()), !stopped);
  }
}

TEST_F(AnimatorPreviewControlsTest, APressOnTheTimeSliderAtItsValueShowsThatFrame)
{
  ASSERT_TRUE(click(timeSlider()));

  EXPECT_FLOAT_EQ(m_stage.preview.seconds(), 0.0f);
  EXPECT_FALSE(m_stage.preview.playing());
  ASSERT_TRUE(m_stage.preview.shown().has_value());
  EXPECT_FLOAT_EQ(m_stage.preview.shown()->clip.phase, 0.0f);
}

TEST_F(AnimatorPreviewControlsTest, AreDrawnOnlyForTheTargetsSceneObjectOrASelectionHoldingIt)
{
  // A prefab body may carry the uuid of the object it was made from.
  const Object prefabBody("Body", m_stage.object->getUUID());
  m_owner = &prefabBody;
  EXPECT_FALSE(click("###previewPlay"));

  const auto other = fixtures::addObject(m_stage.scene, "Other");
  m_owner = other.get();
  EXPECT_FALSE(click("###previewPlay"));

  m_selection = { other->getUUID(), m_stage.object->getUUID() };
  ASSERT_TRUE(click("###previewPlay"));
  EXPECT_EQ(m_stage.preview.shown()->object, m_stage.object->getUUID());
}
