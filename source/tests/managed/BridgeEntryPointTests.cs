using System;
using System.Collections.Generic;
using System.IO;
using System.Numerics;
using System.Runtime.InteropServices;
using System.Text.Json;
using ScriptBridge;
using Xunit;

namespace ECS3DManagedTests;

// Calls Bridge's [UnmanagedCallersOnly] entry points through function pointers, the way the native side
// does, so the UTF-8 argument marshalling and each entry point's routing into the fault gate run here too.
// Shares the BridgeInstances collection with the other classes that touch Bridge's static state.
[Collection("BridgeInstances")]
public sealed unsafe class BridgeEntryPointTests : IDisposable
{
  private class Counter : ScriptBase
  {
    public int Starts;
    public int Stops;
    public int Variables;
    public int Fixeds;
    public float LastDt;
    public bool ThrowInFixed;
    public readonly List<string> Collisions = new();

    public override void start() => Starts++;

    public override void stop() => Stops++;

    public override void variableUpdate() => Variables++;

    public override void fixedUpdate(float dt)
    {
      Fixeds++;
      LastDt = dt;
      if (ThrowInFixed)
      {
        throw new InvalidOperationException("fixed failed");
      }
    }

    public override void onCollisionEnter(string otherUuid) => Collisions.Add("enter:" + otherUuid);

    public override void onCollisionStay(string otherUuid) => Collisions.Add("stay:" + otherUuid);

    public override void onCollisionExit(string otherUuid) => Collisions.Add("exit:" + otherUuid);

    public readonly List<string> Finished = new();
    public bool ThrowInFinished;

    public override void onAnimationFinished(string clipName)
    {
      Finished.Add(clipName);
      if (ThrowInFinished)
      {
        throw new InvalidOperationException("finished failed");
      }
    }
  }

  private class SceneRecorder : SceneScript
  {
    public readonly List<string> Events = new();

    public override void onSceneLoaded() => Events.Add("loaded");

    public override void onObjectSpawned(string uuid) => Events.Add("spawned:" + uuid);

    public override void onPlayerJoined(int slot) => Events.Add("joined:" + slot);
  }

  private enum Mode { Idle, Chase }

  [System.Serializable]
  private struct Leg
  {
    public int from;
    public int via;
    public int to;
  }

  private class Exposed : ScriptBase
  {
    [ExposeToEditor] public float Speed;
    [ExposeToEditor("Count")] public int Number;
    [ExposeToEditor] public bool Flag;
    [ExposeToEditor] public string Label = "";
    [ExposeToEditor] public Vector3 Offset;
    [ExposeToEditor] public Vector2 Cell;
    [ExposeToEditor] public Mode State;
    [ExposeToEditor] public Leg Route;
    public int Hidden = 5;
  }

  private const string Uuid = "entry-uuid";
  private const string Other = "entry-other";

  private readonly string _dir = Path.Combine(Path.GetTempPath(), "ecs3d-entry-" + Guid.NewGuid().ToString("N"));

  public BridgeEntryPointTests()
  {
    Bridge.ResetForTests();
  }

  public void Dispose()
  {
    try
    {
      Bridge.ResetForTests();
    }
    finally
    {
      if (Directory.Exists(_dir))
      {
        Directory.Delete(_dir, recursive: true);
      }
    }
  }

  internal readonly ref struct NativeUtf8
  {
    public readonly IntPtr Ptr;

    public NativeUtf8(string value) => Ptr = Marshal.StringToCoTaskMemUTF8(value);

    public void Dispose() => Marshal.FreeCoTaskMem(Ptr);
  }

  private static T Seed<T>(string className, string uuid = Uuid) where T : ScriptInstance, new()
  {
    var instance = new T();
    Bridge.AddInstance(uuid, className, instance);
    return instance;
  }

  private static byte Healthy(string className, string uuid = Uuid)
  {
    delegate* unmanaged<IntPtr, IntPtr, byte> isScriptHealthy = &Bridge.isScriptHealthy;
    using var u = new NativeUtf8(uuid);
    using var c = new NativeUtf8(className);
    return isScriptHealthy(u.Ptr, c.Ptr);
  }

  private static void Call(delegate* unmanaged<IntPtr, IntPtr, void> entry, string className, string uuid = Uuid)
  {
    using var u = new NativeUtf8(uuid);
    using var c = new NativeUtf8(className);
    entry(u.Ptr, c.Ptr);
  }

  private static void CallFixedUpdate(string className, float dt, string uuid = Uuid)
  {
    delegate* unmanaged<int, float, void> fixedUpdate = &Bridge.fixedUpdate;
    fixedUpdate(TickHandles.Of(Bridge.Key(uuid, className)), dt);
  }

  private static void CallVariableUpdate(string className, string uuid = Uuid)
  {
    delegate* unmanaged<int, void> variableUpdate = &Bridge.variableUpdate;
    variableUpdate(TickHandles.Of(Bridge.Key(uuid, className)));
  }

  private static string TakeString(IntPtr ptr)
  {
    delegate* unmanaged<IntPtr, void> freeString = &Bridge.freeString;
    try
    {
      return Marshal.PtrToStringUTF8(ptr)!;
    }
    finally
    {
      freeString(ptr);
    }
  }

  private void CompileScripts()
  {
    Directory.CreateDirectory(_dir);
    File.WriteAllText(Path.Combine(_dir, "scripts.cs"),
      "using ScriptBridge;\npublic class EntryObject : ScriptBase { }\npublic class EntryScene : SceneScript { }\n");
    Bridge.Initialize(_dir);
  }

  [Fact]
  public void AttachScript_CreatesAnInstanceForACompiledClassAndRefusesAnUnknownOne()
  {
    CompileScripts();
    delegate* unmanaged<IntPtr, IntPtr, int> attach = &Bridge.attachScript;
    using var u = new NativeUtf8(Uuid);
    using var known = new NativeUtf8("EntryObject");
    using var unknown = new NativeUtf8("NoSuchClass");

    Assert.Equal(0, Healthy("EntryObject"));
    Assert.NotEqual(0, attach(u.Ptr, known.Ptr));
    Assert.Equal(1, Healthy("EntryObject"));
    Assert.Equal(0, attach(u.Ptr, unknown.Ptr));
    Assert.Equal(0, Healthy("NoSuchClass"));
  }

  [Fact]
  public void AttachSceneScript_AcceptsOnlyASceneScriptClass()
  {
    CompileScripts();
    delegate* unmanaged<IntPtr, IntPtr, int> attachScene = &Bridge.attachSceneScript;
    using var u = new NativeUtf8("scene-uuid");
    using var scene = new NativeUtf8("EntryScene");
    using var objectClass = new NativeUtf8("EntryObject");

    Assert.NotEqual(0, attachScene(u.Ptr, scene.Ptr));
    Assert.Equal(1, Healthy("EntryScene", "scene-uuid"));
    Assert.Equal(0, attachScene(u.Ptr, objectClass.Ptr));
    Assert.Equal(0, Healthy("EntryObject", "scene-uuid"));
  }

  [Fact]
  public void DetachScript_RemovesTheInstanceAndClearsItsFault()
  {
    var counter = Seed<Counter>("Counter");
    counter.ThrowInFixed = true;
    CallFixedUpdate("Counter", 0.1f);
    Assert.Equal(0, Healthy("Counter"));

    Call(&Bridge.detachScript, "Counter");
    Seed<Counter>("Counter");

    Assert.Equal(1, Healthy("Counter"));
    Call(&Bridge.detachScript, "Counter");
    Assert.Equal(0, Healthy("Counter"));
  }

  [Fact]
  public void StartVariableUpdateAndStop_RouteToTheInstanceUnderTheKey()
  {
    var target = Seed<Counter>("Counter");
    var sibling = Seed<Counter>("Counter", Other);

    Call(&Bridge.start, "Counter");
    CallVariableUpdate("Counter");
    CallVariableUpdate("Counter");
    Call(&Bridge.stop, "Counter");

    Assert.Equal((1, 2, 1), (target.Starts, target.Variables, target.Stops));
    Assert.Equal((0, 0, 0), (sibling.Starts, sibling.Variables, sibling.Stops));
  }

  [Fact]
  public void FixedUpdate_PassesDtToTheInstanceUnderTheKey()
  {
    var target = Seed<Counter>("Counter");
    var sibling = Seed<Counter>("Counter", Other);

    CallFixedUpdate("Counter", 0.25f);

    Assert.Equal(1, target.Fixeds);
    Assert.Equal(0.25f, target.LastDt);
    Assert.Equal(0, sibling.Fixeds);
  }

  [Fact]
  public void LifecycleCallsForAnUnknownKeyAreNoOps()
  {
    var present = Seed<Counter>("Counter");

    Call(&Bridge.start, "Missing");
    CallVariableUpdate("Missing");
    Call(&Bridge.stop, "Missing");
    Call(&Bridge.detachScript, "Missing");
    CallFixedUpdate("Missing", 1f);
    Call(&Bridge.start, "Counter");

    Assert.Equal((1, 0), (present.Starts, present.Fixeds));
  }

  [Fact]
  public void ThrowingFixedUpdate_FaultsOnlyItsOwnKeyAndStopStillRuns()
  {
    var faulty = Seed<Counter>("Counter");
    var healthy = Seed<Counter>("Counter", Other);
    faulty.ThrowInFixed = true;

    CallFixedUpdate("Counter", 0.1f);
    CallVariableUpdate("Counter");
    CallVariableUpdate("Counter", Other);
    Call(&Bridge.stop, "Counter");

    Assert.Equal((1, 0, 1), (faulty.Fixeds, faulty.Variables, faulty.Stops));
    Assert.Equal(1, healthy.Variables);
    Assert.Equal(0, Healthy("Counter"));
    Assert.Equal(1, Healthy("Counter", Other));
  }

  [Theory]
  [InlineData(0, "enter:other-\u00e9")]
  [InlineData(1, "stay:other-\u00e9")]
  [InlineData(2, "exit:other-\u00e9")]
  public void OnCollision_ReachesTheMatchingHandlerWithTheOtherUuidIntact(int eventType, string expected)
  {
    var counter = Seed<Counter>("Counter");
    delegate* unmanaged<IntPtr, IntPtr, IntPtr, int, IntPtr, void> onCollision = &Bridge.onCollision;
    using var u = new NativeUtf8(Uuid);
    using var c = new NativeUtf8("Counter");
    using var other = new NativeUtf8("other-\u00e9");

    onCollision(u.Ptr, c.Ptr, other.Ptr, eventType, IntPtr.Zero);

    Assert.Equal(new[] { expected }, counter.Collisions);
  }

  [Fact]
  public void OnCollision_UnknownEventTypeDoesNothing()
  {
    var counter = Seed<Counter>("Counter");
    delegate* unmanaged<IntPtr, IntPtr, IntPtr, int, IntPtr, void> onCollision = &Bridge.onCollision;
    using var u = new NativeUtf8(Uuid);
    using var c = new NativeUtf8("Counter");
    using var other = new NativeUtf8(Other);

    onCollision(u.Ptr, c.Ptr, other.Ptr, 9, IntPtr.Zero);
    Assert.Empty(counter.Collisions);

    onCollision(u.Ptr, c.Ptr, other.Ptr, 0, IntPtr.Zero);
    Assert.Single(counter.Collisions);
  }

  private static void CallAnimationFinished(string className, string clipName)
  {
    delegate* unmanaged<IntPtr, IntPtr, IntPtr, void> finished = &Bridge.onAnimationFinished;
    using var u = new NativeUtf8(Uuid);
    using var c = new NativeUtf8(className);
    using var clip = new NativeUtf8(clipName);
    finished(u.Ptr, c.Ptr, clip.Ptr);
  }

  [Fact]
  public void OnAnimationFinished_ReachesTheOverrideWithTheClipNameAndASceneScriptIgnoresIt()
  {
    var counter = Seed<Counter>("Counter");
    Seed<SceneRecorder>("Recorder");

    CallAnimationFinished("Counter", "walk-\u00e9");
    CallAnimationFinished("Recorder", "walk");

    Assert.Equal(new[] { "walk-\u00e9" }, counter.Finished);
    Assert.Equal(1, Healthy("Recorder"));
    Assert.Equal(1, Healthy("Counter"));
  }

  [Fact]
  public void OnAnimationFinished_AThrowFaultsTheScript()
  {
    var counter = Seed<Counter>("Counter");
    counter.ThrowInFinished = true;

    CallAnimationFinished("Counter", "walk");
    CallAnimationFinished("Counter", "walk");

    Assert.Single(counter.Finished);
    Assert.Equal(0, Healthy("Counter"));
  }

  [Fact]
  public void OnSceneEvent_ReachesASceneScriptAndSkipsAnUnknownEventCode()
  {
    var scene = Seed<SceneRecorder>("Recorder");
    delegate* unmanaged<IntPtr, IntPtr, int, IntPtr, int, void> onSceneEvent = &Bridge.onSceneEvent;
    using var u = new NativeUtf8(Uuid);
    using var recorder = new NativeUtf8("Recorder");
    using var spawned = new NativeUtf8("spawned-\u00e9");
    using var none = new NativeUtf8("");

    onSceneEvent(u.Ptr, recorder.Ptr, 0, none.Ptr, 0);
    onSceneEvent(u.Ptr, recorder.Ptr, 2, spawned.Ptr, 0);
    onSceneEvent(u.Ptr, recorder.Ptr, 4, none.Ptr, 3);
    onSceneEvent(u.Ptr, recorder.Ptr, 99, none.Ptr, 0);

    Assert.Equal(new[] { "loaded", "spawned:spawned-\u00e9", "joined:3" }, scene.Events);
  }

  [Fact]
  public void GetExposedFields_ListsTheExposedFieldsAndIsEmptyForAMissingInstance()
  {
    Seed<Exposed>("Exposed");
    delegate* unmanaged<IntPtr, IntPtr, IntPtr> getExposedFields = &Bridge.getExposedFields;
    string present;
    string missing;
    using (var u = new NativeUtf8(Uuid))
    using (var c = new NativeUtf8("Exposed"))
    using (var absent = new NativeUtf8("Absent"))
    {
      present = TakeString(getExposedFields(u.Ptr, c.Ptr));
      missing = TakeString(getExposedFields(u.Ptr, absent.Ptr));
    }

    using var doc = JsonDocument.Parse(present);
    var summary = new List<string>();
    foreach (var field in doc.RootElement.EnumerateArray())
    {
      summary.Add($"{field.GetProperty("name").GetString()}|{field.GetProperty("displayName").GetString()}|" +
                  field.GetProperty("type").GetString());
    }

    summary.Sort(StringComparer.Ordinal);
    Assert.Equal(new[] { "Cell|Cell|vector2", "Flag|Flag|bool", "Label|Label|string", "Number|Count|int",
                         "Offset|Offset|vector3", "Route|Route|struct", "Speed|Speed|float", "State|State|enum" },
                 summary);
    Assert.Equal("[]", missing);
  }

  [Fact]
  public void FloatIntAndBoolFields_RoundTripThroughTheEntryPoints()
  {
    var script = Seed<Exposed>("Exposed");
    delegate* unmanaged<IntPtr, IntPtr, IntPtr, float, void> setFloat = &Bridge.setFieldFloat;
    delegate* unmanaged<IntPtr, IntPtr, IntPtr, float> getFloat = &Bridge.getFieldFloat;
    delegate* unmanaged<IntPtr, IntPtr, IntPtr, int, void> setInt = &Bridge.setFieldInt;
    delegate* unmanaged<IntPtr, IntPtr, IntPtr, int> getInt = &Bridge.getFieldInt;
    delegate* unmanaged<IntPtr, IntPtr, IntPtr, byte, void> setBool = &Bridge.setFieldBool;
    delegate* unmanaged<IntPtr, IntPtr, IntPtr, byte> getBool = &Bridge.getFieldBool;
    using var u = new NativeUtf8(Uuid);
    using var c = new NativeUtf8("Exposed");
    using var speed = new NativeUtf8("Speed");
    using var number = new NativeUtf8("Number");
    using var flag = new NativeUtf8("Flag");

    setFloat(u.Ptr, c.Ptr, speed.Ptr, 2.5f);
    setInt(u.Ptr, c.Ptr, number.Ptr, -7);
    setBool(u.Ptr, c.Ptr, flag.Ptr, 1);

    Assert.Equal((2.5f, -7, true), (script.Speed, script.Number, script.Flag));
    Assert.Equal(2.5f, getFloat(u.Ptr, c.Ptr, speed.Ptr));
    Assert.Equal(-7, getInt(u.Ptr, c.Ptr, number.Ptr));
    Assert.Equal(1, getBool(u.Ptr, c.Ptr, flag.Ptr));

    setBool(u.Ptr, c.Ptr, flag.Ptr, 0);

    Assert.False(script.Flag);
    Assert.Equal(0, getBool(u.Ptr, c.Ptr, flag.Ptr));
  }

  [Fact]
  public void StringField_RoundTripsNonAsciiTextThroughTheEntryPoints()
  {
    var script = Seed<Exposed>("Exposed");
    delegate* unmanaged<IntPtr, IntPtr, IntPtr, IntPtr, void> setString = &Bridge.setFieldString;
    delegate* unmanaged<IntPtr, IntPtr, IntPtr, IntPtr> getString = &Bridge.getFieldString;
    using var u = new NativeUtf8(Uuid);
    using var c = new NativeUtf8("Exposed");
    using var label = new NativeUtf8("Label");
    using var value = new NativeUtf8("caf\u00e9 \u4e16\u754c");

    setString(u.Ptr, c.Ptr, label.Ptr, value.Ptr);

    Assert.Equal("caf\u00e9 \u4e16\u754c", script.Label);
    Assert.Equal("caf\u00e9 \u4e16\u754c", TakeString(getString(u.Ptr, c.Ptr, label.Ptr)));
  }

  [Fact]
  public void Vector3Field_RoundTripsThroughTheEntryPoints()
  {
    var script = Seed<Exposed>("Exposed");
    delegate* unmanaged<IntPtr, IntPtr, IntPtr, float, float, float, void> setVector = &Bridge.setFieldVector3;
    delegate* unmanaged<IntPtr, IntPtr, IntPtr, float*, float*, float*, void> getVector = &Bridge.getFieldVector3;
    using var u = new NativeUtf8(Uuid);
    using var c = new NativeUtf8("Exposed");
    using var offset = new NativeUtf8("Offset");
    float x = -1f, y = -1f, z = -1f;

    setVector(u.Ptr, c.Ptr, offset.Ptr, 1f, 2f, 3f);
    getVector(u.Ptr, c.Ptr, offset.Ptr, &x, &y, &z);

    Assert.Equal(new Vector3(1f, 2f, 3f), script.Offset);
    Assert.Equal(new Vector3(1f, 2f, 3f), new Vector3(x, y, z));
  }

  [Fact]
  public void JsonFields_RoundTripThroughTheEntryPoints()
  {
    var script = Seed<Exposed>("Exposed");
    delegate* unmanaged<IntPtr, IntPtr, IntPtr, IntPtr, void> setJson = &Bridge.setFieldJson;
    delegate* unmanaged<IntPtr, IntPtr, IntPtr, IntPtr> getJson = &Bridge.getFieldJson;
    using var u = new NativeUtf8(Uuid);
    using var c = new NativeUtf8("Exposed");
    using var cell = new NativeUtf8("Cell");
    using var state = new NativeUtf8("State");
    using var pair = new NativeUtf8("[1,2]");
    using var chase = new NativeUtf8("\"Chase\"");
    using var removed = new NativeUtf8("\"Flee\"");

    setJson(u.Ptr, c.Ptr, cell.Ptr, pair.Ptr);
    setJson(u.Ptr, c.Ptr, state.Ptr, chase.Ptr);
    setJson(u.Ptr, c.Ptr, state.Ptr, removed.Ptr);

    Assert.Equal(new Vector2(1f, 2f), script.Cell);
    Assert.Equal(Mode.Chase, script.State);
    Assert.Equal(1, Healthy("Exposed"));
    Assert.Equal("[1,2]", TakeString(getJson(u.Ptr, c.Ptr, cell.Ptr)));
    Assert.Equal("\"Chase\"", TakeString(getJson(u.Ptr, c.Ptr, state.Ptr)));

    using var missing = new NativeUtf8("Missing");
    Assert.Equal("", TakeString(getJson(u.Ptr, missing.Ptr, cell.Ptr)));
  }

  [Fact]
  public void ASavedValueIsRestoredAroundThePartThatNoLongerFits()
  {
    var script = Seed<Exposed>("Exposed");
    delegate* unmanaged<IntPtr, IntPtr, IntPtr, IntPtr, void> setSaved = &Bridge.setSavedFieldJson;
    using var u = new NativeUtf8(Uuid);
    using var c = new NativeUtf8("Exposed");
    using var path = new NativeUtf8("Route");
    using var points = new NativeUtf8("{\"from\":1,\"via\":\"x\",\"to\":3}");

    setSaved(u.Ptr, c.Ptr, path.Ptr, points.Ptr);

    Assert.Equal((1, 0, 3), (script.Route.from, script.Route.via, script.Route.to));
    Assert.Equal(1, Healthy("Exposed"));
  }

  [System.Serializable]
  private struct Step
  {
    public Mode mode;
    public int count;
  }

  private class Patrol : ScriptBase
  {
    [ExposeToEditor] public Step Step;
    [ExposeToEditor] public Vector3 Tint = new(float.NaN, 0f, 0f);
  }

  [Fact]
  public void ASavedStructWithARemovedEnumNameKeepsTheOtherMembersForTheNextSync()
  {
    var script = Seed<Patrol>("Patrol");
    delegate* unmanaged<IntPtr, IntPtr, IntPtr, IntPtr, void> setSaved = &Bridge.setSavedFieldJson;
    delegate* unmanaged<IntPtr, IntPtr, IntPtr, IntPtr> getJson = &Bridge.getFieldJson;
    using var u = new NativeUtf8(Uuid);
    using var c = new NativeUtf8("Patrol");
    using var step = new NativeUtf8("Step");
    using var saved = new NativeUtf8("{\"mode\":\"Flee\",\"count\":2}");

    setSaved(u.Ptr, c.Ptr, step.Ptr, saved.Ptr);

    Assert.Equal((default(Mode), 2), (script.Step.mode, script.Step.count));
    Assert.Equal($"{{\"mode\":\"{default(Mode)}\",\"count\":2}}", TakeString(getJson(u.Ptr, c.Ptr, step.Ptr)));
    Assert.Equal(1, Healthy("Patrol"));
  }

  [Fact]
  public void AFloatWrittenAsNullKeepsWhatTheInstanceHolds()
  {
    var script = Seed<Exposed>("Exposed");
    script.Speed = 7f;
    delegate* unmanaged<IntPtr, IntPtr, IntPtr, IntPtr, void> setJson = &Bridge.setFieldJson;
    using var u = new NativeUtf8(Uuid);
    using var c = new NativeUtf8("Exposed");
    using var speed = new NativeUtf8("Speed");
    using var edit = new NativeUtf8("null");

    setJson(u.Ptr, c.Ptr, speed.Ptr, edit.Ptr);

    Assert.Equal(7f, script.Speed);
    Assert.Equal(1, Healthy("Exposed"));
  }

  [Fact]
  public void AVectorPartThatIsNotFiniteStaysWhileTheOthersAreWritten()
  {
    var script = Seed<Patrol>("Patrol");
    delegate* unmanaged<IntPtr, IntPtr, IntPtr, IntPtr, void> setJson = &Bridge.setFieldJson;
    using var u = new NativeUtf8(Uuid);
    using var c = new NativeUtf8("Patrol");
    using var tint = new NativeUtf8("Tint");
    using var edit = new NativeUtf8("[null,5,2]");

    setJson(u.Ptr, c.Ptr, tint.Ptr, edit.Ptr);

    Assert.True(float.IsNaN(script.Tint.X));
    Assert.Equal((5f, 2f), (script.Tint.Y, script.Tint.Z));
  }

  [Fact]
  public void GettingFieldsOfAMissingInstance_ReadsDefaults()
  {
    delegate* unmanaged<IntPtr, IntPtr, IntPtr, float> getFloat = &Bridge.getFieldFloat;
    delegate* unmanaged<IntPtr, IntPtr, IntPtr, int> getInt = &Bridge.getFieldInt;
    delegate* unmanaged<IntPtr, IntPtr, IntPtr, byte> getBool = &Bridge.getFieldBool;
    delegate* unmanaged<IntPtr, IntPtr, IntPtr, IntPtr> getString = &Bridge.getFieldString;
    delegate* unmanaged<IntPtr, IntPtr, IntPtr, float*, float*, float*, void> getVector = &Bridge.getFieldVector3;
    using var u = new NativeUtf8(Uuid);
    using var c = new NativeUtf8("Missing");
    using var field = new NativeUtf8("Speed");
    float x = 9f, y = 9f, z = 9f;

    getVector(u.Ptr, c.Ptr, field.Ptr, &x, &y, &z);

    Assert.Equal(0f, getFloat(u.Ptr, c.Ptr, field.Ptr));
    Assert.Equal(0, getInt(u.Ptr, c.Ptr, field.Ptr));
    Assert.Equal(0, getBool(u.Ptr, c.Ptr, field.Ptr));
    Assert.Equal("", TakeString(getString(u.Ptr, c.Ptr, field.Ptr)));
    Assert.Equal(Vector3.Zero, new Vector3(x, y, z));
  }

  [Fact]
  public void SettingAFieldWithTheWrongType_IsRefusedWithoutFaultingTheScript()
  {
    var script = Seed<Exposed>("Exposed");
    script.Number = 4;
    delegate* unmanaged<IntPtr, IntPtr, IntPtr, IntPtr, void> setString = &Bridge.setFieldString;
    delegate* unmanaged<IntPtr, IntPtr, IntPtr, int, void> setInt = &Bridge.setFieldInt;
    using var u = new NativeUtf8(Uuid);
    using var c = new NativeUtf8("Exposed");
    using var number = new NativeUtf8("Number");
    using var text = new NativeUtf8("12");

    setString(u.Ptr, c.Ptr, number.Ptr, text.Ptr);

    Assert.Equal(4, script.Number);
    Assert.Equal(1, Healthy("Exposed"));

    setInt(u.Ptr, c.Ptr, number.Ptr, 9);

    Assert.Equal(9, script.Number);
  }

  [Fact]
  public void SettingAnIntFieldFromAFloatThatDoesNotFit_IsRefusedWithoutFaultingTheScript()
  {
    var script = Seed<Exposed>("Exposed");
    script.Number = 4;
    delegate* unmanaged<IntPtr, IntPtr, IntPtr, float, void> setFloat = &Bridge.setFieldFloat;
    using var u = new NativeUtf8(Uuid);
    using var c = new NativeUtf8("Exposed");
    using var number = new NativeUtf8("Number");

    setFloat(u.Ptr, c.Ptr, number.Ptr, 1e10f);
    Assert.Equal(4, script.Number);
    Assert.Equal(1, Healthy("Exposed"));

    setFloat(u.Ptr, c.Ptr, number.Ptr, float.NaN);
    Assert.Equal(4, script.Number);
    Assert.Equal(1, Healthy("Exposed"));

    setFloat(u.Ptr, c.Ptr, number.Ptr, 6f);
    Assert.Equal(6, script.Number);
  }

  [UnmanagedCallersOnly]
  private static void FakeLogWrite(int level, IntPtr message)
  {
    // Only its address is compared.
  }

  [UnmanagedCallersOnly]
  private static TransformAccess FakeTransformStart(ulong handle)
  {
    // Only its address is compared.
    return TransformAccess.Done;
  }

  [UnmanagedCallersOnly]
  private static void FakeSetTickNeeds(int handle, int needs)
  {
    // Only its address is compared.
  }

  [UnmanagedCallersOnly]
  private static byte FakePredicate(IntPtr uuid)
  {
    // Only its address is compared.
    return 0;
  }

  [Fact]
  public void RegisterBindings_StoreTheBindingsTheNativeSideHandsOver()
  {
    var previousLog = NativeBindings.Log;
    var previousTransform = NativeBindings.Transform;
    var previousInputUtils = NativeBindings.InputUtils;
    var previousRigidBody = NativeBindings.RigidBody;
    var previousWorld = NativeBindings.World;
    var previousComponentOps = NativeBindings.ComponentOps;
    var previousCamera = NativeBindings.Camera;
    var previousCollider = NativeBindings.Collider;
    var previousModelRenderer = NativeBindings.ModelRenderer;
    var previousLightRenderer = NativeBindings.LightRenderer;
    var previousParticleEmitter = NativeBindings.ParticleEmitter;
    var previousAudioSource = NativeBindings.AudioSource;
    var previousAudioListener = NativeBindings.AudioListener;
    var previousEnvironment = NativeBindings.Environment;
    var previousPlayerController = NativeBindings.PlayerController;
    var previousPostProcessing = NativeBindings.PostProcessing;
    var previousConstantMotion = NativeBindings.ConstantMotion;
    var previousAnimator = NativeBindings.Animator;
    var previousScriptTick = NativeBindings.ScriptTick;
    try
    {
      // Cleared first so a register entry point that stores nothing leaves a null where a fake is expected.
      NativeBindings.Log = default;
      NativeBindings.Transform = default;
      NativeBindings.InputUtils = default;
      NativeBindings.RigidBody = default;
      NativeBindings.World = default;
      NativeBindings.ComponentOps = default;
      NativeBindings.Camera = default;
      NativeBindings.Collider = default;
      NativeBindings.ModelRenderer = default;
      NativeBindings.LightRenderer = default;
      NativeBindings.ParticleEmitter = default;
      NativeBindings.AudioSource = default;
      NativeBindings.AudioListener = default;
      NativeBindings.Environment = default;
      NativeBindings.PlayerController = default;
      NativeBindings.PostProcessing = default;
      NativeBindings.ConstantMotion = default;
      NativeBindings.Animator = default;
      NativeBindings.ScriptTick = default;

      delegate* unmanaged<int, IntPtr, void> fakeWrite = &FakeLogWrite;
      delegate* unmanaged<ulong, TransformAccess> fakeStart = &FakeTransformStart;
      // bool is not blittable for an UnmanagedCallersOnly method, so the byte-returning fake is only
      // retyped; it is never called.
      delegate* unmanaged<IntPtr, byte> fakeAddress = &FakePredicate;
      delegate* unmanaged<IntPtr, bool> fakePredicate = (delegate* unmanaged<IntPtr, bool>)(void*)fakeAddress;
      delegate* unmanaged<IntPtr, IntPtr, bool> fakeComponentPredicate =
        (delegate* unmanaged<IntPtr, IntPtr, bool>)(void*)fakeAddress;

      delegate* unmanaged<LogBindings, void> registerLog = &Bridge.registerLogBindings;
      delegate* unmanaged<TransformBindings, void> registerTransform = &Bridge.registerTransformBindings;
      delegate* unmanaged<InputUtilsBindings, void> registerInputUtils = &Bridge.registerInputUtilsBindings;
      delegate* unmanaged<RigidBodyBindings, void> registerRigidBody = &Bridge.registerRigidBodyBindings;
      delegate* unmanaged<WorldBindings, void> registerWorld = &Bridge.registerWorldBindings;
      delegate* unmanaged<ComponentOpsBindings, void> registerComponentOps = &Bridge.registerComponentOpsBindings;
      delegate* unmanaged<CameraBindings, void> registerCamera = &Bridge.registerCameraBindings;
      delegate* unmanaged<ColliderBindings, void> registerCollider = &Bridge.registerColliderBindings;
      delegate* unmanaged<ModelRendererBindings, void> registerModelRenderer = &Bridge.registerModelRendererBindings;
      delegate* unmanaged<LightRendererBindings, void> registerLightRenderer = &Bridge.registerLightRendererBindings;
      delegate* unmanaged<ParticleEmitterBindings, void> registerParticleEmitter =
        &Bridge.registerParticleEmitterBindings;
      delegate* unmanaged<AudioSourceBindings, void> registerAudioSource = &Bridge.registerAudioSourceBindings;
      delegate* unmanaged<AudioListenerBindings, void> registerAudioListener = &Bridge.registerAudioListenerBindings;
      delegate* unmanaged<EnvironmentBindings, void> registerEnvironment = &Bridge.registerEnvironmentBindings;
      delegate* unmanaged<PlayerControllerBindings, void> registerPlayerController =
        &Bridge.registerPlayerControllerBindings;
      delegate* unmanaged<PostProcessingBindings, void> registerPostProcessing =
        &Bridge.registerPostProcessingBindings;
      delegate* unmanaged<ConstantMotionBindings, void> registerConstantMotion =
        &Bridge.registerConstantMotionBindings;
      delegate* unmanaged<AnimatorBindings, void> registerAnimator = &Bridge.registerAnimatorBindings;
      delegate* unmanaged<int, int, void> fakeTickNeeds = &FakeSetTickNeeds;
      delegate* unmanaged<ScriptTickBindings, void> registerScriptTick = &Bridge.registerScriptTickBindings;

      registerLog(new LogBindings { write = fakeWrite });
      registerTransform(new TransformBindings { start = fakeStart });
      registerInputUtils(new InputUtilsBindings { windowIsFocusedForObject = fakePredicate });
      registerRigidBody(new RigidBodyBindings { has = fakePredicate });
      registerWorld(new WorldBindings { objectExists = fakePredicate });
      registerComponentOps(new ComponentOpsBindings { hasComponent = fakeComponentPredicate });
      registerCamera(new CameraBindings { has = fakePredicate });
      registerCollider(new ColliderBindings { has = fakePredicate });
      registerModelRenderer(new ModelRendererBindings { has = fakePredicate });
      registerLightRenderer(new LightRendererBindings { has = fakePredicate });
      registerParticleEmitter(new ParticleEmitterBindings { has = fakePredicate });
      registerAudioSource(new AudioSourceBindings { has = fakePredicate });
      registerAudioListener(new AudioListenerBindings { has = fakePredicate });
      registerEnvironment(new EnvironmentBindings { has = fakePredicate });
      registerPlayerController(new PlayerControllerBindings { has = fakePredicate });
      registerScriptTick(new ScriptTickBindings { setTickNeeds = fakeTickNeeds });
      registerPostProcessing(new PostProcessingBindings { has = fakePredicate });
      registerConstantMotion(new ConstantMotionBindings { has = fakePredicate });
      registerAnimator(new AnimatorBindings { has = fakePredicate });

      Assert.True(NativeBindings.Log.write == fakeWrite);
      Assert.True(NativeBindings.Transform.start == fakeStart);
      Assert.True(NativeBindings.InputUtils.windowIsFocusedForObject == fakePredicate);
      Assert.True(NativeBindings.RigidBody.has == fakePredicate);
      Assert.True(NativeBindings.World.objectExists == fakePredicate);
      Assert.True(NativeBindings.ComponentOps.hasComponent == fakeComponentPredicate);
      Assert.True(NativeBindings.Camera.has == fakePredicate);
      Assert.True(NativeBindings.Collider.has == fakePredicate);
      Assert.True(NativeBindings.ModelRenderer.has == fakePredicate);
      Assert.True(NativeBindings.LightRenderer.has == fakePredicate);
      Assert.True(NativeBindings.ParticleEmitter.has == fakePredicate);
      Assert.True(NativeBindings.AudioSource.has == fakePredicate);
      Assert.True(NativeBindings.AudioListener.has == fakePredicate);
      Assert.True(NativeBindings.Environment.has == fakePredicate);
      Assert.True(NativeBindings.PlayerController.has == fakePredicate);
      Assert.True(NativeBindings.PostProcessing.has == fakePredicate);
      Assert.True(NativeBindings.ConstantMotion.has == fakePredicate);
      Assert.True(NativeBindings.Animator.has == fakePredicate);
      Assert.True(NativeBindings.ScriptTick.setTickNeeds == fakeTickNeeds);
    }
    finally
    {
      NativeBindings.Log = previousLog;
      NativeBindings.Transform = previousTransform;
      NativeBindings.InputUtils = previousInputUtils;
      NativeBindings.RigidBody = previousRigidBody;
      NativeBindings.World = previousWorld;
      NativeBindings.ComponentOps = previousComponentOps;
      NativeBindings.Camera = previousCamera;
      NativeBindings.Collider = previousCollider;
      NativeBindings.ModelRenderer = previousModelRenderer;
      NativeBindings.LightRenderer = previousLightRenderer;
      NativeBindings.ParticleEmitter = previousParticleEmitter;
      NativeBindings.AudioSource = previousAudioSource;
      NativeBindings.AudioListener = previousAudioListener;
      NativeBindings.Environment = previousEnvironment;
      NativeBindings.PlayerController = previousPlayerController;
      NativeBindings.PostProcessing = previousPostProcessing;
      NativeBindings.ConstantMotion = previousConstantMotion;
      NativeBindings.Animator = previousAnimator;
      NativeBindings.ScriptTick = previousScriptTick;
    }
  }
}
