using System;
using System.Diagnostics;
using System.IO;
using System.Linq;
using System.Reflection;
using System.Runtime.InteropServices;
using ScriptBridge;
using Xunit;

namespace ECS3DManagedTests;

// The optimized and debug compile modes, and the symbols both of them carry. Shares the BridgeInstances
// collection because one test drives Bridge's static state.
[Collection("BridgeInstances")]
public class ScriptCompileModeTests : IDisposable
{
  private const int ThrowLine = 7;

  private const string Thrower = """
    using System;

    public static class Thrower
    {
      public static void Boom()
      {
        throw new InvalidOperationException("boom");
      }
    }
    """;

  private readonly string _dir = Path.Combine(Path.GetTempPath(), "ecs3d-mode-" + Guid.NewGuid().ToString("N"));

  public ScriptCompileModeTests()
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

  private string Write(string fileName, string source)
  {
    Directory.CreateDirectory(_dir);
    var path = Path.Combine(_dir, fileName);
    File.WriteAllText(path, source);
    return path;
  }

  private static bool IsOptimizerDisabled(Assembly assembly) =>
    assembly.GetCustomAttribute<DebuggableAttribute>()?.IsJITOptimizerDisabled ?? false;

  [Theory]
  [InlineData(false)]
  [InlineData(true)]
  public void AThrowingScript_NamesItsFileAndLine_AndOnlyDebugDisablesTheOptimizer(bool debug)
  {
    var path = Write("Thrower.cs", Thrower);

    var result = ScriptCompiler.Compile(new[] { path }, debug);
    Assert.True(result.Success, string.Join(Environment.NewLine, result.Errors));

    var context = new ScriptContext(new MemoryStream(result.Assembly!), new MemoryStream(result.Symbols!));
    try
    {
      var assembly = context.Assemblies.Single();
      var boom = assembly.GetType("Thrower")!.GetMethod("Boom")!;

      var thrown = Assert.Throws<TargetInvocationException>(() => boom.Invoke(null, null));

      Assert.Contains($"{path}:line {ThrowLine}", thrown.InnerException!.StackTrace);
      Assert.Equal(debug, IsOptimizerDisabled(assembly));
    }
    finally
    {
      context.Unload();
    }
  }

  [Theory]
  [InlineData(0, false)]
  [InlineData(1, true)]
  public unsafe void TheInitEntryPoint_ReadsTheModeByte(byte mode, bool debug)
  {
    Write("First.cs", "using ScriptBridge;\npublic class First : ScriptBase { }\n");
    delegate* unmanaged<IntPtr, byte, void> init = &Bridge.init;
    var dirs = Marshal.StringToCoTaskMemUTF8(_dir);
    try
    {
      init(dirs, mode);
    }
    finally
    {
      Marshal.FreeCoTaskMem(dirs);
    }

    Assert.Equal(debug, IsOptimizerDisabled(Bridge.LoadedScriptAssembly!));
  }

  [Theory]
  [InlineData(false)]
  [InlineData(true)]
  public void Reload_KeepsTheModeGivenAtInit(bool debug)
  {
    Write("First.cs", "using ScriptBridge;\npublic class First : ScriptBase { }\n");
    Bridge.Initialize(new[] { _dir }, debug);
    Assert.Equal(debug, IsOptimizerDisabled(Bridge.LoadedScriptAssembly!));

    Write("Second.cs", "using ScriptBridge;\npublic class Second : ScriptBase { }\n");
    Assert.True(Bridge.Reload());

    Assert.Equal(2, Bridge.LoadedScriptTypeNames.Count);
    Assert.Equal(debug, IsOptimizerDisabled(Bridge.LoadedScriptAssembly!));
  }
}
