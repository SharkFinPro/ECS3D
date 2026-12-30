using System;
using System.Numerics;
using ScriptBridge;
using Xunit;

namespace ECS3DManagedTests;

[Collection("BridgeInstances")]
public class PostProcessingWrapperTests : IDisposable
{
  private readonly IDisposable _natives = FakeNatives.Install();

  public void Dispose()
  {
    var error = FakeNatives.LastError;
    _natives.Dispose();
    Assert.Null(error);
  }

  [Fact]
  public void Getters_ReadWhatNativeReturns()
  {
    var post = new PostProcessing("obj-1");
    FakeNatives.Set("PostProcessing.getIsVolume", true);
    FakeNatives.Set("PostProcessing.getVolumeSize", new Vector3(2, 3, 4));
    FakeNatives.Set("PostProcessing.getBlendDistance", 5f);
    FakeNatives.Set("PostProcessing.getPriority", -7);
    FakeNatives.Set("PostProcessing.getToneMap", 2);
    FakeNatives.Set("PostProcessing.getAutoExposure", true);
    FakeNatives.Set("PostProcessing.getExposureEv", 1.5f);
    FakeNatives.Set("PostProcessing.getBloom", true);
    FakeNatives.Set("PostProcessing.getBloomIntensity", 0.25f);
    FakeNatives.Set("PostProcessing.getBloomThreshold", 2.5f);

    Assert.True(post.getIsVolume());
    Assert.Equal(new Vector3(2, 3, 4), post.getVolumeSize());
    Assert.Equal(5f, post.getBlendDistance());
    Assert.Equal(-7, post.getPriority());
    Assert.Equal(ToneMap.AcesFitted, post.getToneMap());
    Assert.True(post.getAutoExposure());
    Assert.Equal(1.5f, post.getExposureEv());
    Assert.True(post.getBloom());
    Assert.Equal(0.25f, post.getBloomIntensity());
    Assert.Equal(2.5f, post.getBloomThreshold());
  }

  [Fact]
  public void Setters_PassTheValueToNative()
  {
    var post = new PostProcessing("obj-1");

    post.setIsVolume(true);
    post.setVolumeSize(new Vector3(2, 3, 4));
    post.setBlendDistance(5f);
    post.setPriority(-7);
    post.setToneMap(ToneMap.KhronosPbrNeutral);
    post.setAutoExposure(true);
    post.setExposureEv(1.5f);
    post.setBloom(false);
    post.setBloomIntensity(0.25f);
    post.setBloomThreshold(2.5f);

    Assert.Equal(new[]
    {
      "PostProcessing.setIsVolume(obj-1,1)",
      "PostProcessing.setVolumeSize(obj-1,2,3,4)",
      "PostProcessing.setBlendDistance(obj-1,5)",
      "PostProcessing.setPriority(obj-1,-7)",
      "PostProcessing.setToneMap(obj-1,3)",
      "PostProcessing.setAutoExposure(obj-1,1)",
      "PostProcessing.setExposureEv(obj-1,1.5)",
      "PostProcessing.setBloom(obj-1,0)",
      "PostProcessing.setBloomIntensity(obj-1,0.25)",
      "PostProcessing.setBloomThreshold(obj-1,2.5)"
    }, FakeNatives.Calls);
  }

  [Fact]
  public void TryGetPostProcessing_FalseWithoutComponentAndTrueWithIt()
  {
    FakeNatives.Set("PostProcessing.has", false);
    Assert.False(World.tryGetPostProcessing("u-7", out var missing));
    Assert.Null(missing);

    FakeNatives.Set("PostProcessing.has", true);
    Assert.True(World.tryGetPostProcessing("u-7", out var found));

    found.setBloom(true);
    Assert.Equal("PostProcessing.setBloom(u-7,1)", FakeNatives.Calls[^1]);
  }
}
