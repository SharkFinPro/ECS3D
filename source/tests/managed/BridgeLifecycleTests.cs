using System;
using System.IO;
using System.Linq;
using ScriptBridge;
using Xunit;

namespace ECS3DManagedTests;

// The fault gate and the init/reload sweep over Bridge's static state. Shares the BridgeInstances
// collection with ScriptLookupTests, and resets that state around every test.
[Collection("BridgeInstances")]
public class BridgeLifecycleTests : IDisposable
{
  private class StopCounter : ScriptBase
  {
    public int StopCalls { get; private set; }

    public override void stop() => StopCalls++;
  }

  private class StopThrower : ScriptBase
  {
    public override void stop() => throw new InvalidOperationException("stop failed");
  }

  public sealed class HostileException : Exception
  {
    public override string Message => throw new InvalidOperationException("message is hostile");
  }

  private const string Uuid = "lifecycle-uuid";
  private const string ClassName = "LifecycleScript";

  private readonly string _dir = Path.Combine(Path.GetTempPath(), "ecs3d-bridge-" + Guid.NewGuid().ToString("N"));

  public BridgeLifecycleTests()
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

  private void WriteScript(string fileName, string source)
  {
    Directory.CreateDirectory(_dir);
    File.WriteAllText(Path.Combine(_dir, fileName), source);
  }

  private static string ScriptSource(string className) =>
    $"using ScriptBridge;\npublic class {className} : ScriptBase {{ }}\n";

  private static void Fault(string uuid, string className)
  {
    Assert.False(Bridge.RunGuarded(uuid, className, "test", () => throw new InvalidOperationException("boom")));
  }

  [Fact]
  public void ResetForTests_DropsEventSubscriptions()
  {
    var fired = 0;
    Bridge.Events.subscribe("owner", "ping", _ => fired++);

    // Positive control: the subscription is live until the reset.
    Assert.Equal(1, Bridge.Events.publish("ping", null));
    Assert.Equal(1, fired);

    Bridge.ResetForTests();

    Assert.Equal(0, Bridge.Events.publish("ping", null));
    Assert.Equal(1, fired);
  }

  [Fact]
  public void RunGuarded_ThrowingActionReturnsFalseAndFaultsKey()
  {
    var calls = 0;

    var ran = Bridge.RunGuarded(Uuid, ClassName, "test", () =>
    {
      calls++;
      throw new InvalidOperationException("boom");
    });

    Assert.False(ran);
    Assert.Equal(1, calls);

    Assert.False(Bridge.RunGuarded(Uuid, ClassName, "test", () => calls++));
    Assert.Equal(1, calls);
  }

  [Fact]
  public void RunGuarded_FaultDoesNotAffectOtherKeys()
  {
    var calls = 0;
    Fault(Uuid, ClassName);

    Assert.True(Bridge.RunGuarded(Uuid, "OtherClass", "test", () => calls++));
    Assert.True(Bridge.RunGuarded("other-uuid", ClassName, "test", () => calls++));
    Assert.Equal(2, calls);
    Assert.False(Bridge.RunGuarded(Uuid, ClassName, "test", () => calls++));
    Assert.Equal(2, calls);
  }

  [Fact]
  public void RunGuarded_SuccessfulActionReturnsTrueAndKeepsRunning()
  {
    var calls = 0;

    Assert.True(Bridge.RunGuarded(Uuid, ClassName, "test", () => calls++));
    Assert.True(Bridge.RunGuarded(Uuid, ClassName, "test", () => calls++));
    Assert.Equal(2, calls);
  }

  [Fact]
  public void RunGuarded_BypassRunsOnFaultedKey()
  {
    var calls = 0;
    Fault(Uuid, ClassName);
    Assert.False(Bridge.RunGuarded(Uuid, ClassName, "test", () => calls++));
    Assert.Equal(0, calls);

    Assert.True(Bridge.RunGuarded(Uuid, ClassName, "test", () => calls++, bypassFaultGate: true));
    Assert.Equal(1, calls);
  }

  [Fact]
  public void RunGuarded_BypassStillContainsAThrow()
  {
    Fault(Uuid, ClassName);

    var thrown = Record.Exception(() => Assert.False(
      Bridge.RunGuarded(Uuid, ClassName, "test", () => throw new InvalidOperationException("again"),
                        bypassFaultGate: true)));

    Assert.Null(thrown);
  }

  [Fact]
  public void RunGuardedWithResult_ReturnsValueUntilFaulted()
  {
    Assert.Equal(7, Bridge.RunGuarded(Uuid, ClassName, "test", () => 7, -1));

    var thrown = Bridge.RunGuarded<int>(Uuid, ClassName, "test", () => throw new InvalidOperationException("boom"), -1);

    Assert.Equal(-1, thrown);
    Assert.Equal(-1, Bridge.RunGuarded(Uuid, ClassName, "test", () => 7, -1));
    Assert.Equal(7, Bridge.RunGuarded("other-uuid", ClassName, "test", () => 7, -1));
  }

  [Fact]
  public void RunGuardedWithResult_FaultedKeySkipsTheFunction()
  {
    var calls = 0;
    Fault(Uuid, ClassName);

    var value = Bridge.RunGuarded(Uuid, ClassName, "test", () =>
    {
      calls++;
      return 7;
    }, -1);

    Assert.Equal(-1, value);
    Assert.Equal(0, calls);
  }

  [Fact]
  public void RunGuarded_ExceptionWithThrowingMessageIsStillContained()
  {
    var calls = 0;

    var thrown = Record.Exception(() => Assert.False(
      Bridge.RunGuarded(Uuid, ClassName, "test", () => throw new HostileException())));

    Assert.Null(thrown);
    Assert.False(Bridge.RunGuarded(Uuid, ClassName, "test", () => calls++));
    Assert.Equal(0, calls);
    Assert.True(Bridge.RunGuarded(Uuid, "OtherClass", "test", () => calls++));
    Assert.Equal(1, calls);
  }

  [Fact]
  public void Initialize_CompilesScriptsFromDirectory()
  {
    WriteScript("script.cs", ScriptSource(ClassName));

    Bridge.Initialize(_dir);

    Assert.Equal(new[] { ClassName }, Bridge.LoadedScriptTypeNames);
  }

  [Fact]
  public void JoinedScriptClassNames_ListsEveryLoadedClassSortedWithItsKind()
  {
    Assert.Null(Bridge.JoinedScriptClassNames());

    WriteScript("b.cs", ScriptSource("Zeta"));
    WriteScript("a.cs", ScriptSource("Alpha"));
    WriteScript("m.cs", "using ScriptBridge;\npublic class Middle : SceneScript { }\n");
    Bridge.Initialize(_dir);

    Assert.Equal("Alpha\tobject\nMiddle\tscene\nZeta\tobject", Bridge.JoinedScriptClassNames());
  }

  [Fact]
  public void JoinedScriptClassNames_MarksASceneScriptThatOverridesPreviewItselfOrByInheritance()
  {
    WriteScript("p.cs", """
                        using ScriptBridge;
                        public class Base : SceneScript { public override void preview(float time) { } }
                        public class Child : Base { }
                        public class Hider : SceneScript { public new void preview(float time) { } }
                        public class Lookalike : ScriptBase { public void preview(float time) { } }
                        """);
    Bridge.Initialize(_dir);

    Assert.Equal("Base\tscene\tpreview\nChild\tscene\tpreview\nHider\tscene\nLookalike\tobject",
                 Bridge.JoinedScriptClassNames());
  }

  [Fact]
  public void JoinedScriptClassNames_IsEmptyNotNullOnceAnEmptyDirectoryHasCompiled()
  {
    Assert.Null(Bridge.JoinedScriptClassNames());

    Directory.CreateDirectory(_dir);
    Bridge.Initialize(_dir);

    Assert.Equal("", Bridge.JoinedScriptClassNames());
  }

  [Fact]
  public void JoinedScriptClassNames_IsEmptyNotNullOnceAMissingDirectoryHasCompiled()
  {
    Assert.Null(Bridge.JoinedScriptClassNames());

    Bridge.Initialize(Path.Combine(_dir, "missing"));

    Assert.Equal("", Bridge.JoinedScriptClassNames());
  }

  [Fact]
  public void Initialize_MissingDirectoryLeavesLoadedTypesAsTheyWere()
  {
    var loadedDir = Path.Combine(_dir, "loaded");
    Directory.CreateDirectory(loadedDir);
    File.WriteAllText(Path.Combine(loadedDir, "script.cs"), ScriptSource(ClassName));
    Bridge.Initialize(loadedDir);
    Assert.Equal(new[] { ClassName }, Bridge.LoadedScriptTypeNames);

    var thrown = Record.Exception(() => Bridge.Initialize(Path.Combine(_dir, "missing")));

    Assert.Null(thrown);
    Assert.Equal(new[] { ClassName }, Bridge.LoadedScriptTypeNames);
  }

  [Fact]
  public void Initialize_EmptyDirectoryLeavesLoadedTypesAsTheyWere()
  {
    var loadedDir = Path.Combine(_dir, "loaded");
    var emptyDir = Path.Combine(_dir, "empty");
    Directory.CreateDirectory(loadedDir);
    Directory.CreateDirectory(emptyDir);
    File.WriteAllText(Path.Combine(loadedDir, "script.cs"), ScriptSource(ClassName));
    Bridge.Initialize(loadedDir);
    Assert.Equal(new[] { ClassName }, Bridge.LoadedScriptTypeNames);

    var thrown = Record.Exception(() => Bridge.Initialize(emptyDir));

    Assert.Null(thrown);
    Assert.Equal(new[] { ClassName }, Bridge.LoadedScriptTypeNames);
  }

  [Fact]
  public void Reload_ClearsInstancesAndFaultsAndLoadsNewTypes()
  {
    WriteScript("script.cs", ScriptSource("FirstScript"));
    Bridge.Initialize(_dir);
    Assert.Equal(new[] { "FirstScript" }, Bridge.LoadedScriptTypeNames);

    var healthy = new StopCounter();
    Bridge.AddInstance(Uuid, "Healthy", healthy);
    Bridge.AddInstance(Uuid, "Faulted", new StopCounter());
    Fault(Uuid, "Faulted");
    Assert.True(Bridge.TryFindScript(Uuid, "Healthy", out _));

    WriteScript("script.cs", ScriptSource("SecondScript"));
    Bridge.Reload();

    Assert.Equal(1, healthy.StopCalls);
    Assert.False(Bridge.TryFindScript(Uuid, "Healthy", out _));
    Assert.False(Bridge.TryFindScript(Uuid, "Faulted", out _));
    Assert.Equal(new[] { "SecondScript" }, Bridge.LoadedScriptTypeNames);

    // A fresh instance under the previously faulted key is live again, so the fault set was cleared.
    Bridge.AddInstance(Uuid, "Faulted", new StopCounter());
    Assert.True(Bridge.TryFindScript(Uuid, "Faulted", out _));
  }

  [Fact]
  public void Initialize_AgainWithOtherDirectoriesSwapsTheScripts()
  {
    var firstDir = Path.Combine(_dir, "first");
    var secondDir = Path.Combine(_dir, "second");
    Directory.CreateDirectory(firstDir);
    Directory.CreateDirectory(secondDir);
    File.WriteAllText(Path.Combine(firstDir, "script.cs"), ScriptSource("FirstScript"));
    File.WriteAllText(Path.Combine(secondDir, "script.cs"), ScriptSource("SecondScript"));

    Bridge.Initialize(firstDir);
    Assert.Equal(new[] { "FirstScript" }, Bridge.LoadedScriptTypeNames);

    var instance = new StopCounter();
    Bridge.AddInstance(Uuid, "Healthy", instance);
    Assert.True(Bridge.TryFindScript(Uuid, "Healthy", out _));

    Bridge.Initialize(secondDir);

    Assert.Equal(new[] { "SecondScript" }, Bridge.LoadedScriptTypeNames);
    Assert.Equal(1, instance.StopCalls);
    Assert.False(Bridge.TryFindScript(Uuid, "Healthy", out _));
  }

  [Fact]
  public void Initialize_AgainWithScriptsThatDoNotCompileKeepsThePreviousScripts()
  {
    var firstDir = Path.Combine(_dir, "first");
    var brokenDir = Path.Combine(_dir, "broken");
    Directory.CreateDirectory(firstDir);
    Directory.CreateDirectory(brokenDir);
    File.WriteAllText(Path.Combine(firstDir, "script.cs"), ScriptSource("FirstScript"));
    File.WriteAllText(Path.Combine(brokenDir, "script.cs"),
                      "using ScriptBridge;\npublic class Broken : ScriptBase { int x = ; }\n");

    Bridge.Initialize(firstDir);
    Bridge.Initialize(brokenDir);

    Assert.Equal(new[] { "FirstScript" }, Bridge.LoadedScriptTypeNames);
  }

  [Fact]
  public void Initialize_WithTwoDirectoriesLoadsClassesFromBoth()
  {
    var builtInDir = Path.Combine(_dir, "builtin");
    var projectDir = Path.Combine(_dir, "project");
    Directory.CreateDirectory(builtInDir);
    Directory.CreateDirectory(projectDir);
    File.WriteAllText(Path.Combine(builtInDir, "script.cs"), ScriptSource("BuiltInScript"));
    File.WriteAllText(Path.Combine(projectDir, "script.cs"), ScriptSource("ProjectScript"));

    Bridge.Initialize(new[] { builtInDir, projectDir });

    Assert.Equal(new[] { "BuiltInScript", "ProjectScript" }, Bridge.LoadedScriptTypeNames.OrderBy(name => name).ToArray());
  }

  [Fact]
  public void Reload_ThrowingStopIsContainedAndOthersStillStop()
  {
    WriteScript("script.cs", ScriptSource(ClassName));
    Bridge.Initialize(_dir);

    var first = new StopCounter();
    var second = new StopCounter();
    Bridge.AddInstance(Uuid, "First", first);
    Bridge.AddInstance(Uuid, "Thrower", new StopThrower());
    Bridge.AddInstance(Uuid, "Second", second);

    var thrown = Record.Exception(() => Bridge.Reload());

    Assert.Null(thrown);
    Assert.Equal(1, first.StopCalls);
    Assert.Equal(1, second.StopCalls);
    Assert.False(Bridge.TryFindScript(Uuid, "Thrower", out _));
    Assert.Equal(new[] { ClassName }, Bridge.LoadedScriptTypeNames);
  }

  [Fact]
  public void Reload_StopWithThrowingMessageIsContained()
  {
    WriteScript("script.cs", ScriptSource(ClassName));
    Bridge.Initialize(_dir);
    var after = new StopCounter();
    Bridge.AddInstance(Uuid, "Hostile", new HostileStop());
    Bridge.AddInstance(Uuid, "After", after);

    var thrown = Record.Exception(() => Bridge.Reload());

    Assert.Null(thrown);
    Assert.Equal(1, after.StopCalls);
    Assert.Equal(new[] { ClassName }, Bridge.LoadedScriptTypeNames);
  }

  private class UpdateCounter : ScriptBase
  {
    public int Updates { get; private set; }
    public float LastDt { get; private set; }

    public override void fixedUpdate(float dt)
    {
      LastDt = dt;
      Updates++;
    }
  }

  [Fact]
  public void Reload_CompileErrorKeepsPreviousTypesInstancesAndFaults()
  {
    WriteScript("script.cs", ScriptSource(ClassName));
    Bridge.Initialize(_dir);
    var instance = new UpdateCounter();
    Bridge.AddInstance(Uuid, ClassName, instance);
    Bridge.AddInstance(Uuid, "Faulted", new StopCounter());
    Fault(Uuid, "Faulted");
    Assert.True(Bridge.IsHealthy(Uuid, ClassName));

    WriteScript("script.cs", "using ScriptBridge;\npublic class Broken : ScriptBase { int x = ; }\n");
    var replaced = Bridge.Reload();

    Assert.False(replaced);
    Assert.Equal(new[] { ClassName }, Bridge.LoadedScriptTypeNames);
    Assert.True(Bridge.TryFindScript(Uuid, ClassName, out _));
    Assert.True(Bridge.IsHealthy(Uuid, ClassName));
    Assert.False(Bridge.IsHealthy(Uuid, "Faulted"));
    Assert.True(Bridge.RunGuarded(Uuid, ClassName, "test", () => instance.fixedUpdate(0.1f)));
    Assert.Equal(1, instance.Updates);
    Assert.Equal(0.1f, instance.LastDt);
  }

  [Fact]
  public void Reload_DropsEventSubscriptionsOnceTheNewScriptsReplaceTheOld()
  {
    WriteScript("script.cs", ScriptSource("FirstScript"));
    Bridge.Initialize(_dir);
    var fired = 0;
    Bridge.Events.subscribe("owner", "ping", _ => fired++);

    // Positive control: the subscription is live until the reload.
    Assert.Equal(1, Bridge.Events.publish("ping", null));
    Assert.Equal(1, fired);

    WriteScript("script.cs", ScriptSource("SecondScript"));
    Assert.True(Bridge.Reload());

    Assert.Equal(0, Bridge.Events.publish("ping", null));
    Assert.Equal(1, fired);
  }

  [Fact]
  public void Reload_CompileErrorLeavesInstancesRunningAndSubscriptionsLive()
  {
    WriteScript("script.cs", ScriptSource(ClassName));
    Bridge.Initialize(_dir);
    var instance = new StopCounter();
    Bridge.AddInstance(Uuid, ClassName, instance);
    var fired = 0;
    Bridge.Events.subscribe("owner", "ping", _ => fired++);

    WriteScript("script.cs", "using ScriptBridge;\npublic class Broken : ScriptBase { int x = ; }\n");
    Assert.False(Bridge.Reload());

    Assert.Equal(0, instance.StopCalls);
    Assert.True(Bridge.TryFindScript(Uuid, ClassName, out _));
    Assert.Equal(1, Bridge.Events.publish("ping", null));
    Assert.Equal(1, fired);
  }

  [Fact]
  public void Reload_AfterDeletingAllSourcesUnloadsTheOldScripts()
  {
    WriteScript("script.cs", ScriptSource(ClassName));
    Bridge.Initialize(_dir);
    var instance = new StopCounter();
    Bridge.AddInstance(Uuid, ClassName, instance);

    File.Delete(Path.Combine(_dir, "script.cs"));

    Assert.True(Bridge.Reload());
    Assert.Equal(1, instance.StopCalls);
    Assert.Empty(Bridge.LoadedScriptTypeNames);
    Assert.False(Bridge.TryFindScript(Uuid, ClassName, out _));
  }

  [Fact]
  public void Reload_AfterDeletingTheDirectoryUnloadsTheOldScripts()
  {
    WriteScript("script.cs", ScriptSource(ClassName));
    Bridge.Initialize(_dir);
    Bridge.AddInstance(Uuid, ClassName, new StopCounter());

    Directory.Delete(_dir, recursive: true);

    Assert.True(Bridge.Reload());
    Assert.Empty(Bridge.LoadedScriptTypeNames);
    Assert.False(Bridge.TryFindScript(Uuid, ClassName, out _));
  }

  [Fact]
  public void Reload_SuccessReportsTheReplacement()
  {
    WriteScript("script.cs", ScriptSource("FirstScript"));
    Bridge.Initialize(_dir);
    var instance = new StopCounter();
    Bridge.AddInstance(Uuid, "First", instance);

    WriteScript("script.cs", ScriptSource("SecondScript"));

    Assert.True(Bridge.Reload());
    Assert.Equal(1, instance.StopCalls);
    Assert.False(Bridge.TryFindScript(Uuid, "First", out _));
    Assert.Equal(new[] { "SecondScript" }, Bridge.LoadedScriptTypeNames);
  }

  [Fact]
  public void Reload_RecoversOnceTheSourceCompilesAgain()
  {
    WriteScript("script.cs", "using ScriptBridge;\npublic class Broken : ScriptBase { int x = ; }\n");
    Bridge.Initialize(_dir);
    Assert.Empty(Bridge.LoadedScriptTypeNames);

    WriteScript("script.cs", ScriptSource(ClassName));
    Bridge.Reload();

    Assert.Equal(new[] { ClassName }, Bridge.LoadedScriptTypeNames);
  }

  private string WriteIn(string dir, string fileName, string source)
  {
    Directory.CreateDirectory(dir);
    var path = Path.Combine(dir, fileName);
    File.WriteAllText(path, source);
    return path;
  }

  [Fact]
  public void Initialize_CompilesScriptsFromEveryDirectoryTogether()
  {
    var builtIn = Path.Combine(_dir, "builtin");
    var project = Path.Combine(_dir, "project");
    WriteIn(builtIn, "a.cs", ScriptSource("BuiltInScript"));
    WriteIn(project, "b.cs", ScriptSource("ProjectScript"));

    Bridge.Initialize(new[] { builtIn, project });

    Assert.Equal(new[] { "BuiltInScript", "ProjectScript" }, Bridge.LoadedScriptTypeNames.OrderBy(n => n));
  }

  [Fact]
  public void Initialize_ScriptsInANestedProjectFolderAreIncluded()
  {
    var builtIn = Path.Combine(_dir, "builtin");
    var project = Path.Combine(_dir, "project");
    WriteIn(builtIn, "a.cs", ScriptSource("BuiltInScript"));
    WriteIn(Path.Combine(project, "enemies"), "b.cs", ScriptSource("NestedScript"));

    Bridge.Initialize(new[] { builtIn, project });

    Assert.Contains("NestedScript", Bridge.LoadedScriptTypeNames);
  }

  [Fact]
  public void Initialize_ProjectScriptsCanUseABuiltInClass()
  {
    var builtIn = Path.Combine(_dir, "builtin");
    var project = Path.Combine(_dir, "project");
    WriteIn(builtIn, "a.cs", "using ScriptBridge;\npublic class Base : ScriptBase { }\n");
    WriteIn(project, "b.cs", "public class Derived : Base { }\n");

    Bridge.Initialize(new[] { builtIn, project });

    Assert.Equal(new[] { "Base", "Derived" }, Bridge.LoadedScriptTypeNames.OrderBy(n => n));
  }

  [Fact]
  public void Initialize_ProjectScriptsDirectoryMayBeMissing()
  {
    var builtIn = Path.Combine(_dir, "builtin");
    WriteIn(builtIn, "a.cs", ScriptSource("BuiltInScript"));

    var thrown = Record.Exception(() => Bridge.Initialize(new[] { builtIn, Path.Combine(_dir, "project") }));

    Assert.Null(thrown);
    Assert.Equal(new[] { "BuiltInScript" }, Bridge.LoadedScriptTypeNames);
  }

  [Fact]
  public void Initialize_ScriptsInTheProjectAloneStillCompileWhenTheBuiltInDirectoryIsMissing()
  {
    var project = Path.Combine(_dir, "project");
    WriteIn(project, "b.cs", ScriptSource("ProjectScript"));

    Bridge.Initialize(new[] { Path.Combine(_dir, "missing"), project });

    Assert.Equal(new[] { "ProjectScript" }, Bridge.LoadedScriptTypeNames);
  }

  [Fact]
  public void CollectSourceFiles_SkipsBinObjAndDotFolders()
  {
    var project = Path.Combine(_dir, "project");
    var kept = WriteIn(Path.Combine(project, "enemies"), "keep.cs", ScriptSource("Kept"));
    WriteIn(Path.Combine(project, "obj", "Debug"), "gen.cs", ScriptSource("Generated"));
    WriteIn(Path.Combine(project, "bin"), "b.cs", ScriptSource("Binary"));
    WriteIn(Path.Combine(project, ".vs"), "h.cs", ScriptSource("Hidden"));

    var files = Bridge.CollectSourceFiles(new[] { project });

    Assert.Equal(new[] { kept }, files);
  }

  [Fact]
  public void Initialize_ADuplicateClassAcrossDirectoriesLoadsNothing()
  {
    var builtIn = Path.Combine(_dir, "builtin");
    var project = Path.Combine(_dir, "project");
    WriteIn(builtIn, "a.cs", ScriptSource("Shared"));
    WriteIn(project, "b.cs", ScriptSource("Shared"));

    Bridge.Initialize(new[] { builtIn, project });

    Assert.Empty(Bridge.LoadedScriptTypeNames);
  }

  [Fact]
  public void DuplicateAcrossDirectories_ErrorNamesBothFiles()
  {
    var builtIn = Path.Combine(_dir, "builtin");
    var project = Path.Combine(_dir, "project");
    var first = WriteIn(builtIn, "a.cs", ScriptSource("Shared"));
    var second = WriteIn(project, "b.cs", ScriptSource("Shared"));

    var result = ScriptCompiler.Compile(Bridge.CollectSourceFiles(new[] { builtIn, project }), debug: false);

    Assert.False(result.Success);
    var message = Assert.Single(result.DuplicateMessages);
    Assert.Contains(first, message);
    Assert.Contains(second, message);
  }

  [Fact]
  public void Reload_ADuplicateAcrossDirectoriesKeepsThePreviousScripts()
  {
    var builtIn = Path.Combine(_dir, "builtin");
    var project = Path.Combine(_dir, "project");
    WriteIn(builtIn, "a.cs", ScriptSource("Shared"));
    Bridge.Initialize(new[] { builtIn, project });
    Assert.Equal(new[] { "Shared" }, Bridge.LoadedScriptTypeNames);

    WriteIn(project, "b.cs", ScriptSource("Shared"));

    Assert.False(Bridge.Reload());
    Assert.Equal(new[] { "Shared" }, Bridge.LoadedScriptTypeNames);
  }

  [Fact]
  public void Reload_PicksUpAFileAddedToTheProjectDirectory()
  {
    var builtIn = Path.Combine(_dir, "builtin");
    var project = Path.Combine(_dir, "project");
    WriteIn(builtIn, "a.cs", ScriptSource("BuiltInScript"));
    Bridge.Initialize(new[] { builtIn, project });
    Assert.Equal(new[] { "BuiltInScript" }, Bridge.LoadedScriptTypeNames);

    WriteIn(project, "b.cs", ScriptSource("ProjectScript"));

    Assert.True(Bridge.Reload());
    Assert.Equal(new[] { "BuiltInScript", "ProjectScript" }, Bridge.LoadedScriptTypeNames.OrderBy(n => n));
  }

  private class HostileStop : ScriptBase
  {
    public override void stop() => throw new HostileException();
  }
}
