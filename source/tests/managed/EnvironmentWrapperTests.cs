using System;
using System.Linq;
using System.Numerics;
using System.Runtime.InteropServices;
using ScriptBridge;
using Xunit;

namespace ECS3DManagedTests;

[Collection("BridgeInstances")]
public class EnvironmentWrapperTests : IDisposable
{
  private readonly IDisposable _natives = FakeNatives.Install();

  public void Dispose()
  {
    var error = FakeNatives.LastError;
    _natives.Dispose();
    Assert.Null(error);
  }

  [Fact]
  public void GetSky_ReadsWhatNativeWrites_AndIsDefaultWithoutTheComponent()
  {
    var environment = new SceneEnvironment("obj-1");
    var canned = new SkySettings { ZenithColor = new Vector3(1f, 2f, 3f), StarDensity = 0.5f };
    FakeNatives.Set("Environment.getSky", canned);

    Assert.Equal(default(SkySettings), environment.getSky());

    FakeNatives.Set("Environment.has", true);
    Assert.Equal(canned, environment.getSky());
  }

  [Fact]
  public void SetSky_PassesEveryFieldToNative()
  {
    var sky = new SkySettings
    {
      ZenithColor = new Vector3(1f, 2f, 3f),
      HorizonColor = new Vector3(4f, 5f, 6f),
      GroundColor = new Vector3(7f, 8f, 9f),
      HorizonFalloff = 10f,
      DiscDirection = new Vector3(11f, 12f, 13f),
      DiscColor = new Vector3(14f, 15f, 16f),
      DiscRadius = 17f,
      DiscGlow = 18f,
      DiscGlowFalloff = 19f,
      StarIntensity = 20f,
      StarDensity = 21f
    };

    new SceneEnvironment("obj-1").setSky(sky);

    var set = Assert.Single(FakeEnvironmentNatives.SkiesSet);
    Assert.Equal("obj-1", set.Uuid);
    Assert.Equal(sky, set.Sky);
  }

  [Fact]
  public void GetFog_ReadsWhatNativeWrites_AndIsDefaultWithoutTheComponent()
  {
    var environment = new SceneEnvironment("obj-1");
    var canned = new FogSettings { Color = new Vector3(1f, 2f, 3f), Density = 0.5f };
    FakeNatives.Set("Environment.getFog", canned);

    Assert.Equal(default(FogSettings), environment.getFog());

    FakeNatives.Set("Environment.has", true);
    Assert.Equal(canned, environment.getFog());
  }

  [Fact]
  public void SetFog_PassesEveryFieldToNative()
  {
    var fog = new FogSettings
    {
      Color = new Vector3(1f, 2f, 3f),
      Density = 4f,
      HeightFalloff = 5f,
      BaseHeight = 6f,
      Anisotropy = 7f,
      MaxDistance = 8f,
      AmbientIntensity = 9f
    };

    new SceneEnvironment("obj-1").setFog(fog);

    var set = Assert.Single(FakeEnvironmentNatives.FogsSet);
    Assert.Equal("obj-1", set.Uuid);
    Assert.Equal(fog, set.Fog);
  }

  [Fact]
  public void TryGetEnvironment_FalseWithoutComponentAndTrueWithIt()
  {
    FakeNatives.Set("Environment.has", false);
    Assert.False(World.tryGetEnvironment("u-6", out var missing));
    Assert.Null(missing);

    FakeNatives.Set("Environment.has", true);
    Assert.True(World.tryGetEnvironment("u-6", out var found));

    found.setSky(default);
    Assert.Equal("Environment.setSky(u-6)", FakeNatives.Calls[^1]);
  }

  [Fact]
  public void SkySettings_HasTheNativeLayout()
  {
    string[] fields =
    {
      "ZenithColor", "HorizonColor", "GroundColor", "HorizonFalloff", "DiscDirection", "DiscColor", "DiscRadius",
      "DiscGlow", "DiscGlowFalloff", "StarIntensity", "StarDensity"
    };

    Assert.Equal(84, Marshal.SizeOf<SkySettings>());
    Assert.Equal(new[] { 0, 12, 24, 36, 40, 52, 64, 68, 72, 76, 80 },
      fields.Select(f => (int)Marshal.OffsetOf<SkySettings>(f)).ToArray());
  }

  [Fact]
  public void FogSettings_HasTheNativeLayout()
  {
    string[] fields =
    {
      "Color", "Density", "HeightFalloff", "BaseHeight", "Anisotropy", "MaxDistance", "AmbientIntensity"
    };

    Assert.Equal(36, Marshal.SizeOf<FogSettings>());
    Assert.Equal(new[] { 0, 12, 16, 20, 24, 28, 32 },
      fields.Select(f => (int)Marshal.OffsetOf<FogSettings>(f)).ToArray());
  }
}
