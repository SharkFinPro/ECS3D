using System;
using System.Collections.Generic;
using System.IO;
using System.Linq;
using System.Runtime.InteropServices;
using ScriptBridge;
using Xunit;

namespace ECS3DManagedTests;

// A project script that calls an obsolete member still compiles, and its author is told where.
[Collection("BridgeInstances")]
public sealed unsafe class ObsoleteWarningTests : IDisposable
{
  private const int Warn = 3;

  private static readonly List<(int Level, string Message)> Lines = new();

  private readonly LogBindings _log = NativeBindings.Log;
  private readonly string _dir = Path.Combine(Path.GetTempPath(), "ecs3d-obsolete-" + Guid.NewGuid().ToString("N"));

  public ObsoleteWarningTests()
  {
    Bridge.ResetForTests();
    Lines.Clear();
    NativeBindings.Log = new LogBindings { write = &WriteLog };
    Directory.CreateDirectory(_dir);
  }

  public void Dispose()
  {
    Bridge.ResetForTests();
    NativeBindings.Log = _log;
    Directory.Delete(_dir, recursive: true);
  }

  private void Initialize(int calls)
  {
    var body = string.Concat(Enumerable.Repeat("    transform.setPosition(1, 2, 3);\n", calls));
    File.WriteAllText(Path.Combine(_dir, "Old.cs"),
      "using ScriptBridge;\npublic class Old : ScriptBase\n{\n  public override void start()\n  {\n" + body +
      "  }\n}\n");
    Bridge.Initialize(new[] { _dir });
  }

  private static string[] Warnings() => Lines.Where(l => l.Level == Warn).Select(l => l.Message).ToArray();

  [Fact]
  public void AnObsoleteCallCompilesAndWarnsOnceWithItsFileAndLine()
  {
    Initialize(1);

    Assert.Equal(new[] { "Old" }, Bridge.LoadedScriptTypeNames);
    var warning = Assert.Single(Warnings());
    Assert.Contains("Old.cs(6,", warning);
    Assert.Contains("setLocalPosition or setWorldPosition", warning);
  }

  [Fact]
  public void ManyObsoleteCallsAreListedUpToALimit()
  {
    Initialize(13);

    var warnings = Warnings();
    Assert.Equal(11, warnings.Length);
    Assert.Contains("3 more", warnings[^1]);
  }

  [UnmanagedCallersOnly]
  private static void WriteLog(int level, IntPtr message) =>
    Lines.Add((level, Marshal.PtrToStringUTF8(message) ?? ""));
}
