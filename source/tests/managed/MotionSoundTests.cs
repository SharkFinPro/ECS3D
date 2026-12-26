using System;
using System.Collections.Generic;
using System.Globalization;
using System.Linq;
using System.Numerics;
using System.Reflection;
using System.Runtime.InteropServices;
using ScriptBridge;
using Xunit;

namespace ECS3DManagedTests;

// Shared setup for the sound starter suites: FakeNatives, a recording Log binding and the calls made on a source.
public abstract unsafe class SoundScriptFixture : IDisposable
{
  private readonly IDisposable _natives = FakeNatives.Install();
  private readonly LogBindings _originalLog = NativeBindings.Log;

  private static readonly List<(int Level, string Message)> LogCalls = new();

  [UnmanagedCallersOnly]
  private static void RecordLog(int level, IntPtr message)
    => LogCalls.Add((level, Marshal.PtrToStringUTF8(message) ?? ""));

  protected SoundScriptFixture()
  {
    LogCalls.Clear();
    NativeBindings.Log = new LogBindings { write = &RecordLog };
    FakeNatives.Set("AudioSource.has", true);
  }

  public void Dispose()
  {
    NativeBindings.Log = _originalLog;
    LogCalls.Clear();
    var error = FakeNatives.LastError;
    _natives.Dispose();
    Assert.Null(error);
  }

  protected static string[] Warnings() => LogCalls.Where(c => c.Level == 3).Select(c => c.Message).ToArray();

  protected static void SetField(object script, string name, object value) =>
    script.GetType().GetField(name, BindingFlags.Instance | BindingFlags.NonPublic)!.SetValue(script, value);

  protected static void Authored(float volume, float pitch)
  {
    FakeNatives.Set("AudioSource.getVolume", volume);
    FakeNatives.Set("AudioSource.getPitch", pitch);
  }

  protected static int Count(string name) =>
    FakeNatives.Calls.Count(c => c.StartsWith(name + "(", StringComparison.Ordinal));

  // The value of the newest call to a setter.
  protected static float Last(string name)
  {
    var call = FakeNatives.Calls.Last(c => c.StartsWith(name + "(", StringComparison.Ordinal));
    return float.Parse(call.Substring(call.LastIndexOf(',') + 1).TrimEnd(')'), CultureInfo.InvariantCulture);
  }
}

// MotionSound against FakeNatives.
[Collection("BridgeInstances")]
public class MotionSoundTests : SoundScriptFixture
{
  private const float Dt = 0.1f;

  private float _x;

  private MotionSound NewSound(float smoothSeconds = 0.0f, float volume = 0.7f)
  {
    Authored(volume, 2.0f);
    var sound = new MotionSound { EntityId = "cart" };
    sound.initComponents();
    SetField(sound, "m_smoothSeconds", smoothSeconds);
    FakeNatives.Set("Transform.getPosition:cart", Vector3.Zero);
    sound.start();
    return sound;
  }

  // One tick at this many meters per second.
  private void Move(MotionSound sound, float speed, float dt = Dt)
  {
    _x += speed * StarterUtils.UnitsPerMeter * dt;
    FakeNatives.Set("Transform.getPosition:cart", new Vector3(_x, 0f, 0f));
    sound.fixedUpdate(dt);
  }

  [Fact]
  public void StartSilencesTheSource_AndItStaysSilentAtRestAndAtOrBelowMinSpeed()
  {
    var sound = NewSound();
    Assert.Equal(0.0f, Last("AudioSource.setVolume"));

    Move(sound, 0.0f);
    Move(sound, 0.019f);

    Assert.Equal(1, Count("AudioSource.setVolume"));
    Assert.Equal(2.0f * 0.85f, Last("AudioSource.setPitch"), 1e-4f);
  }

  [Fact]
  public void FullSpeedAndAboveGivesTheAuthoredVolumeAndTheMaxPitch()
  {
    var sound = NewSound();

    Move(sound, 1.0f);
    Assert.Equal(0.7f, Last("AudioSource.setVolume"), 1e-6f);
    Assert.Equal(2.0f * 1.15f, Last("AudioSource.setPitch"), 1e-4f);

    Move(sound, 5.0f);
    Assert.Equal(2, Count("AudioSource.setVolume"));
    Assert.Equal(1, Count("AudioSource.setPitch"));
  }

  [Fact]
  public void HalfwaySpeedIsHalfVolumeAndTheBasePitch()
  {
    var sound = NewSound(volume: 1.0f);

    Move(sound, 1.0f);
    Move(sound, 0.51f);

    Assert.Equal(0.5f, Last("AudioSource.setVolume"), 0.02f);
    Assert.Equal(2.0f, Last("AudioSource.setPitch"), 0.02f);
  }

  [Fact]
  public void SmoothingFadesInAndSettlesAtExactlyZeroAfterStopping()
  {
    var sound = NewSound(smoothSeconds: 0.15f);

    Move(sound, 1.0f);
    var first = Last("AudioSource.setVolume");
    Assert.InRange(first, 0.1f, 0.6f);

    for (var tick = 0; tick < 30; tick++)
    {
      Move(sound, 1.0f);
    }

    Assert.Equal(0.7f, Last("AudioSource.setVolume"), 1e-6f);

    for (var tick = 0; tick < 30; tick++)
    {
      Move(sound, 0.0f);
    }

    Assert.Equal(0.0f, Last("AudioSource.setVolume"));
    var calls = Count("AudioSource.setVolume") + Count("AudioSource.setPitch");
    Move(sound, 0.0f);
    Assert.Equal(calls, Count("AudioSource.setVolume") + Count("AudioSource.setPitch"));
  }

  [Fact]
  public void SmoothingDoesNotDependOnTheTickRate()
  {
    var sound = NewSound(smoothSeconds: 0.15f, volume: 1.0f);
    Move(sound, 1.0f, 0.1f);
    var coarse = Last("AudioSource.setVolume");

    var fine = NewSound(smoothSeconds: 0.15f, volume: 1.0f);
    _x = 0.0f;
    for (var tick = 0; tick < 10; tick++)
    {
      Move(fine, 1.0f, 0.01f);
    }

    Assert.Equal(coarse, Last("AudioSource.setVolume"), 0.02f);
  }

  [Theory]
  [InlineData(0.02f)]
  [InlineData(0.01f)]
  public void AFullSpeedNotAboveMinSpeed_SwitchesStraightToFullVolume(float fullSpeed)
  {
    var sound = NewSound();
    SetField(sound, "m_fullSpeed", fullSpeed);

    Move(sound, 0.05f);

    Assert.Equal(0.7f, Last("AudioSource.setVolume"), 1e-6f);
  }

  [Fact]
  public void AJumpTooFastToBeMovementIsIgnored()
  {
    var sound = NewSound();

    Move(sound, 60.0f);
    Assert.Equal(1, Count("AudioSource.setVolume"));

    Move(sound, 1.0f);
    Assert.Equal(0.7f, Last("AudioSource.setVolume"), 1e-6f);
  }

  [Fact]
  public void ANonPositiveDtDoesNothing()
  {
    var sound = NewSound();

    sound.fixedUpdate(0.0f);
    sound.fixedUpdate(-1.0f);

    Assert.Equal(1, Count("AudioSource.setVolume"));
    Assert.Equal(0, Count("AudioSource.setPitch"));
  }

  [Fact]
  public void WithoutAnAudioSourceItWarnsOnceAndDoesNothing()
  {
    FakeNatives.Set("AudioSource.has", false);
    var sound = NewSound();

    Move(sound, 1.0f);
    Move(sound, 1.0f);

    Assert.Single(Warnings());
    Assert.Equal(0, Count("AudioSource.setVolume"));
  }
}
