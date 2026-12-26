using System;
using System.Collections.Generic;
using System.Globalization;
using System.Linq;
using System.Numerics;
using ScriptBridge;
using Xunit;

namespace ECS3DManagedTests;

// ImpactSound against FakeNatives: "bell" is the host, "ball" the body that meets it.
[Collection("BridgeInstances")]
public class ImpactSoundTests : SoundScriptFixture
{
  private const float Dt = 0.02f;

  private static ImpactSound NewSound(bool hostHasBody = true)
  {
    Authored(0.8f, 1.0f);
    FakeNatives.Set("RigidBody.has:bell", hostHasBody);
    FakeNatives.Set("RigidBody.has:ball", true);
    FakeNatives.SetString("World.overlapSphere", "ball");
    var sound = new ImpactSound { EntityId = "bell" };
    sound.initComponents();
    SetField(sound, "m_cooldown", 0.0f);
    SetField(sound, "m_pitchVariation", 0.0f);
    sound.start();
    return sound;
  }

  private static void Velocity(float x, float y = 0.0f) =>
    FakeNatives.Set("RigidBody.getVelocity", new Vector3(x, y, 0.0f));

  // Three ticks (all the script remembers) at one velocity, then a contact that leaves another.
  private static void Hit(ImpactSound sound, float before, float after = 0.0f)
  {
    Velocity(before);
    Ticks(sound, 3);
    Velocity(after);
    sound.onCollisionEnter("ball");
  }

  private static int Strikes() => Count("AudioSource.restart");

  private static void Ticks(ImpactSound sound, int count)
  {
    for (var tick = 0; tick < count; tick++)
    {
      sound.fixedUpdate(Dt);
    }
  }

  [Fact]
  public void AStrikePlaysAndRestartsOnce_WithTheAuthoredVolumeAtFullSpeed()
  {
    var sound = NewSound();

    Hit(sound, 3.0f);

    Assert.Equal(1, Strikes());
    Assert.Equal(1.0f, Last("AudioSource.setPlaying"));
    // The authored volume is already set, so it is not sent again.
    Assert.Equal(0, Count("AudioSource.setVolume"));
    Assert.Equal(0, Count("AudioSource.setPitch"));
  }

  [Fact]
  public void SofterHitsAreQuieter_DownToAFloor()
  {
    var sound = NewSound();

    Hit(sound, 1.4f);
    Assert.Equal(0.8f * 0.6f, Last("AudioSource.setVolume"), 0.01f);

    Hit(sound, 0.31f);
    Assert.Equal(0.8f * 0.2f, Last("AudioSource.setVolume"), 0.01f);
  }

  [Fact]
  public void AHitBelowMinSpeedIsSilent()
  {
    var sound = NewSound();

    Hit(sound, 0.29f);

    Assert.Equal(0, Strikes());
  }

  [Fact]
  public void ARestingContactStaysSilent()
  {
    var sound = NewSound();

    Ticks(sound, 3);
    sound.onCollisionEnter("ball");

    Assert.Equal(0, Strikes());
  }

  [Fact]
  public void ABodyStruckAtRestSounds()
  {
    var sound = NewSound();

    Hit(sound, 0.0f, 2.0f);

    Assert.Equal(1, Strikes());
  }

  [Fact]
  public void AHitSlowedForATickBeforeTheContactStillCounts()
  {
    var sound = NewSound();
    Velocity(3.0f);
    sound.fixedUpdate(Dt);
    Velocity(0.1f);
    sound.fixedUpdate(Dt);

    Velocity(0.0f);
    sound.onCollisionEnter("ball");

    Assert.Equal(1, Strikes());
  }

  [Fact]
  public void CooldownHoldsBackTheNextStrike()
  {
    var sound = NewSound();
    SetField(sound, "m_cooldown", 0.08f);

    Hit(sound, 3.0f);
    Hit(sound, 3.0f);
    Assert.Equal(1, Strikes());

    Ticks(sound, 5);
    Hit(sound, 3.0f);
    Assert.Equal(2, Strikes());
  }

  [Fact]
  public void AStaticHostMeasuresWhatTheOtherBodyLost()
  {
    var sound = NewSound(hostHasBody: false);

    Hit(sound, 3.0f);

    Assert.Equal(1, Strikes());
  }

  [Fact]
  public void AStaticHostIsSilentForABodyThatKeepsItsVelocity()
  {
    var sound = NewSound(hostHasBody: false);

    Hit(sound, 3.0f, 3.0f);

    Assert.Equal(0, Strikes());
  }

  [Fact]
  public void AStaticHostIgnoresABodyItDidNotSeeComing()
  {
    var sound = NewSound(hostHasBody: false);
    FakeNatives.SetString("World.overlapSphere", "");
    sound.fixedUpdate(Dt);

    Velocity(0.0f, 2.0f);
    sound.onCollisionEnter("ball");

    Assert.Equal(0, Strikes());
  }

  [Fact]
  public void ATriggerHostUsesTheSpeedOfTheBodyPassingThrough()
  {
    FakeNatives.Set("Collider.has", true);
    FakeNatives.Set("Collider.getIsTrigger", true);
    var sound = NewSound(hostHasBody: false);

    Hit(sound, 2.0f, 2.0f);

    Assert.Equal(1, Strikes());
  }

  [Fact]
  public void AnObjectWithoutARigidBodyDoesNotStrikeAStaticHost()
  {
    var sound = NewSound(hostHasBody: false);
    FakeNatives.Set("RigidBody.has:ball", false);

    Hit(sound, 3.0f);

    Assert.Equal(0, Strikes());
  }

  private static void Gravity()
  {
    FakeNatives.Set("RigidBody.getDoGravity", true);
    FakeNatives.Set("RigidBody.getGravity", -9.81f);
  }

  // Three ticks of free fall from this downward speed, then the velocity the next tick leaves.
  private static void Fall(ImpactSound sound, float speed)
  {
    for (var tick = 0; tick < 3; tick++)
    {
      Velocity(0.0f, -(speed + 9.81f * Dt * tick));
      sound.fixedUpdate(Dt);
    }

    Velocity(0.0f, -(speed + 9.81f * Dt * 3));
  }

  [Theory]
  [InlineData(true)]
  [InlineData(false)]
  public void AGrazeWhileFallingIsSilent(bool hostHasBody)
  {
    Gravity();
    var sound = NewSound(hostHasBody);
    SetField(sound, "m_minSpeed", 0.1f);

    Fall(sound, 1.0f);
    sound.onCollisionEnter("ball");

    Assert.Equal(0, Strikes());
  }

  [Theory]
  [InlineData(true)]
  [InlineData(false)]
  public void ALandingUnderGravityStillStrikes(bool hostHasBody)
  {
    Gravity();
    var sound = NewSound(hostHasBody);

    Fall(sound, 2.0f);
    Velocity(0.0f);
    sound.onCollisionEnter("ball");

    Assert.Equal(1, Strikes());
  }

  [Fact]
  public void ARestingContactUnderGravityStaysSilent()
  {
    Gravity();
    var sound = NewSound();
    SetField(sound, "m_minSpeed", 0.1f);

    Ticks(sound, 3);
    sound.onCollisionEnter("ball");

    Assert.Equal(0, Strikes());
  }

  [Fact]
  public void FreeFallIntoATriggerIsSilent()
  {
    Gravity();
    FakeNatives.Set("Collider.has", true);
    FakeNatives.Set("Collider.getIsTrigger:ball", true);
    var sound = NewSound();

    Fall(sound, 3.0f);
    sound.onCollisionEnter("ball");

    Assert.Equal(0, Strikes());
  }

  [Theory]
  [InlineData(true)]
  [InlineData(false)]
  public void AContactWithATriggerIsIgnored(bool hostHasBody)
  {
    FakeNatives.Set("Collider.has", true);
    FakeNatives.Set("Collider.getIsTrigger:ball", true);
    var sound = NewSound(hostHasBody);

    Hit(sound, 3.0f);

    Assert.Equal(0, Strikes());
  }

  [Fact]
  public void AStaticBoxHostWatchesAsFarAsItsColliderReaches()
  {
    FakeNatives.Set("Collider.has", true);
    FakeNatives.Set("Collider.getShape", (int)ColliderShape.Box);
    FakeNatives.Set("Collider.getBoxOffset.ok", true);
    FakeNatives.Set("Collider.getBoxSize.ok", true);
    FakeNatives.Set("Collider.getBoxSize", new Vector3(5f, 1f, 1f));
    FakeNatives.Set("Transform.getScale", new Vector3(2f, 1f, 1f));
    var sound = NewSound(hostHasBody: false);

    sound.fixedUpdate(Dt);

    var call = FakeNatives.Calls.Last(c => c.StartsWith("World.overlapSphere(", StringComparison.Ordinal));
    var radius = float.Parse(call.Split(',')[3], CultureInfo.InvariantCulture);
    Assert.Equal(MathF.Sqrt(102.0f) + 5.0f, radius, 1e-3f);
  }

  // The pitch each of many strikes left on the source.
  private static List<float> Pitches(ImpactSound sound, int strikes)
  {
    var pitches = new List<float>();
    for (var strike = 0; strike < strikes; strike++)
    {
      Hit(sound, 3.0f);
      pitches.Add(Count("AudioSource.setPitch") > 0 ? Last("AudioSource.setPitch") : 1.0f);
    }

    return pitches;
  }

  [Fact]
  public void SemitonesPickFromTheList_NeverTheSameOneTwiceInARow()
  {
    var sound = NewSound();
    SetField(sound, "m_semitones", "0, 4, 7");

    var pitches = Pitches(sound, 40);

    var allowed = new[] { 1.0f, MathF.Pow(2f, 4f / 12f), MathF.Pow(2f, 7f / 12f) };
    Assert.All(pitches, p => Assert.Contains(allowed, a => MathF.Abs(a - p) < 1e-4f));
    Assert.All(pitches.Zip(pitches.Skip(1)), pair => Assert.NotEqual(pair.First, pair.Second));
  }

  [Fact]
  public void ASingleSemitoneRepeats()
  {
    var sound = NewSound();
    SetField(sound, "m_semitones", "-12");

    Assert.All(Pitches(sound, 3), p => Assert.Equal(0.5f, p, 1e-4f));
  }

  [Fact]
  public void BadSemitonesAreIgnoredWithOneWarning()
  {
    var sound = NewSound();
    SetField(sound, "m_semitones", "x, 12, NaN,");

    var pitches = Pitches(sound, 3);

    Assert.All(pitches, p => Assert.Equal(2.0f, p, 1e-4f));
    Assert.Single(Warnings());
  }

  [Fact]
  public void WithoutSemitonesThePitchVariesWithinTheFraction()
  {
    var sound = NewSound();
    SetField(sound, "m_pitchVariation", 0.1f);

    var pitches = Pitches(sound, 20);

    Assert.All(pitches, p => Assert.InRange(p, 0.9f, 1.1f));
    Assert.True(pitches.Distinct().Count() > 1);
  }

  [Fact]
  public void TheSourceStopsAfterRingSeconds_AndANewStrikeRenewsTheTimer()
  {
    var sound = NewSound();
    SetField(sound, "m_ringSeconds", 0.2f);

    Hit(sound, 3.0f);
    Ticks(sound, 5);
    Hit(sound, 3.0f);
    Ticks(sound, 7);
    Assert.Equal(1.0f, Last("AudioSource.setPlaying"));

    Ticks(sound, 5);
    Assert.Equal(0.0f, Last("AudioSource.setPlaying"));
    var calls = Count("AudioSource.setPlaying");
    Ticks(sound, 20);
    Assert.Equal(calls, Count("AudioSource.setPlaying"));
  }

  [Fact]
  public void WithoutAnAudioSourceItWarnsOnceAndDoesNothing()
  {
    FakeNatives.Set("AudioSource.has", false);
    var sound = NewSound();

    Hit(sound, 3.0f);
    Hit(sound, 3.0f);

    Assert.Single(Warnings());
    Assert.Equal(0, Strikes());
  }
}
