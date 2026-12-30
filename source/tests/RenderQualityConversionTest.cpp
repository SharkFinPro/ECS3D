#include <gtest/gtest.h>

#include "RenderQualityConversion.h"

TEST(RenderQualityConversion, TheDefaultsAreTheRenderersOwnWithCompression)
{
  const vke::LevelOfDetail renderer;
  const auto levelOfDetail = toLevelOfDetail({});

  EXPECT_FLOAT_EQ(levelOfDetail.pixelError, renderer.pixelError);
  EXPECT_EQ(levelOfDetail.finestLevel, renderer.finestLevel);
  EXPECT_EQ(toFinestModelLod({}), 0u);
  EXPECT_EQ(toMaxTextureDimension({}), 0u);
  EXPECT_EQ(toTextureCompression({}), vke::TextureCompression::fast);
}

TEST(RenderQualityConversion, PassesEverySettingOn)
{
  const renderQualitySettings::RenderQuality values {
    .pixelError = 4.0f,
    .finestModelLevel = 2,
    .maxTextureSize = 1024,
    .compressTextures = false
  };

  EXPECT_FLOAT_EQ(toLevelOfDetail(values).pixelError, 4.0f);
  EXPECT_EQ(toLevelOfDetail(values).finestLevel, 0u);
  EXPECT_EQ(toMaxTextureDimension(values), 1024u);
  EXPECT_EQ(toFinestModelLod(values), 2u);
  EXPECT_EQ(toTextureCompression(values), vke::TextureCompression::none);
}

TEST(RenderQualityConversion, LevelOfDetailOffDrawsEveryModelWhole)
{
  renderQualitySettings::RenderQuality values { .pixelError = 4.0f, .finestModelLevel = 2 };

  EXPECT_TRUE(toLevelOfDetail(values).isEnabled());
  EXPECT_EQ(toFinestModelLod(values), 2u);

  values.levelOfDetail = false;

  EXPECT_FLOAT_EQ(toLevelOfDetail(values).pixelError, 0.0f);
  EXPECT_EQ(toFinestModelLod(values), 0u);
}

TEST(RenderQualityConversion, ReportsCompressionOffWhenTheRendererUsesNone)
{
  const renderQualitySettings::RenderQuality values { .compressTextures = true };

  EXPECT_FALSE(withActiveCompression(values, vke::TextureCompression::none).compressTextures);
}

TEST(RenderQualityConversion, ReportsCompressionOnWhenTheRendererCompresses)
{
  const renderQualitySettings::RenderQuality values { .compressTextures = false };

  EXPECT_TRUE(withActiveCompression(values, vke::TextureCompression::fast).compressTextures);
}

TEST(RenderQualityConversion, ReportingTheActiveCompressionKeepsEveryOtherSetting)
{
  const renderQualitySettings::RenderQuality values {
    .levelOfDetail = false,
    .pixelError = 4.0f,
    .finestModelLevel = 2,
    .maxTextureSize = 1024
  };

  const auto reported = withActiveCompression(values, vke::TextureCompression::none);

  EXPECT_EQ(reported.levelOfDetail, values.levelOfDetail);
  EXPECT_FLOAT_EQ(reported.pixelError, values.pixelError);
  EXPECT_EQ(reported.finestModelLevel, values.finestModelLevel);
  EXPECT_EQ(reported.maxTextureSize, values.maxTextureSize);
}
