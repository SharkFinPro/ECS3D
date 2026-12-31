using System;
using System.Collections.Generic;
using System.IO;
using System.Linq;
using System.Numerics;
using System.Reflection;
using System.Runtime.Loader;
using ScriptBridge;
using Xunit;

namespace ECS3DManagedTests;

// Compiles every shipped script through ScriptCompiler, the same step Bridge uses at runtime, so a
// binding rename that breaks a shipped script fails here instead of at the developer's first run.
public class ShippedScriptsCompileTests : IDisposable
{
  private const string BuiltIn = "built-in";

  private readonly string _dir = Path.Combine(Path.GetTempPath(), "ecs3d-compile-" + Guid.NewGuid().ToString("N"));

  public void Dispose()
  {
    if (Directory.Exists(_dir))
    {
      Directory.Delete(_dir, recursive: true);
    }
  }

  private static string SourceRoot() =>
    typeof(ShippedScriptsCompileTests).Assembly
      .GetCustomAttributes<AssemblyMetadataAttribute>()
      .Single(a => a.Key == "ECS3DSourceRoot").Value!;

  private static string[] CsFiles(string directory) =>
    Directory.Exists(directory)
      ? Directory.GetFiles(directory, "*.cs", SearchOption.AllDirectories).OrderBy(f => f, StringComparer.Ordinal).ToArray()
      : Array.Empty<string>();

  private static string[] BuiltInFiles() => CsFiles(Path.Combine(SourceRoot(), "libs", "scripting", "UserScripts"));

  private static string[] TemplateDirs()
  {
    var templates = Path.Combine(SourceRoot(), "templates");
    if (!Directory.Exists(templates))
    {
      return Array.Empty<string>();
    }

    return Directory.GetDirectories(templates)
      .Where(d => Directory.Exists(Path.Combine(d, "scripts")))
      .OrderBy(d => d, StringComparer.Ordinal)
      .ToArray();
  }

  public static IEnumerable<object[]> ScriptSets()
  {
    yield return new object[] { BuiltIn };
    foreach (var dir in TemplateDirs())
    {
      yield return new object[] { Path.GetFileName(dir) };
    }
  }

  private static string[] FilesForSet(string set) =>
    set == BuiltIn
      ? BuiltInFiles()
      : BuiltInFiles().Concat(CsFiles(Path.Combine(SourceRoot(), "templates", set, "scripts"))).ToArray();

  private string Write(string fileName, string source)
  {
    Directory.CreateDirectory(_dir);
    var path = Path.Combine(_dir, fileName);
    File.WriteAllText(path, source);
    return path;
  }

  private static string Describe(ScriptCompileResult result) =>
    string.Join(Environment.NewLine,
      result.DuplicateMessages.Concat(result.Errors.Select(e => e.ToString())));

  private static List<string> UnsupportedFields(byte[] assembly)
  {
    var context = new AssemblyLoadContext("unsupported-fields", isCollectible: true);
    try
    {
      using var ms = new MemoryStream(assembly);
      var asm = context.LoadFromStream(ms);
      return ScriptCompiler.UnsupportedExposedFields(asm)
        .Select(u => $"{u.scriptType.Name}.{u.field.Name}: {u.field.FieldType.Name}")
        .ToList();
    }
    finally
    {
      context.Unload();
    }
  }

  private static List<(string Name, bool Marked)> ColorNamedFields(byte[] assembly)
  {
    var context = new AssemblyLoadContext("color-fields", isCollectible: true);
    try
    {
      using var ms = new MemoryStream(assembly);
      var asm = context.LoadFromStream(ms);
      var flags = BindingFlags.Instance | BindingFlags.Public | BindingFlags.NonPublic | BindingFlags.DeclaredOnly;
      return asm.GetTypes()
        .SelectMany(t => t.GetFields(flags))
        .Where(f => f.FieldType == typeof(Vector3) && f.IsDefined(typeof(ExposeToEditorAttribute))
          && new[] { "Color", "Zenith", "Horizon" }.Any(s => f.Name.EndsWith(s, StringComparison.Ordinal)))
        .Select(f => ($"{f.DeclaringType!.Name}.{f.Name}", f.IsDefined(typeof(ColorAttribute))))
        .ToList();
    }
    finally
    {
      context.Unload();
    }
  }

  [Theory]
  [MemberData(nameof(ScriptSets))]
  public void ShippedScripts_MarkTheirColorFields(string set)
  {
    var result = ScriptCompiler.Compile(FilesForSet(set), debug: false);
    Assert.True(result.Success, Describe(result));

    var fields = ColorNamedFields(result.Assembly!);

    Assert.Contains(fields, f => f.Name == "DayNightCycle.m_dayColor");
    Assert.Empty(fields.Where(f => !f.Marked).Select(f => f.Name));
  }

  [Fact]
  public void BuiltInSet_IsNotVacuous()
  {
    var files = BuiltInFiles();

    Assert.NotEmpty(files);
    Assert.Contains(files, f => Path.GetFileName(f) == "PlayerScript.cs");
  }

  [Theory]
  [MemberData(nameof(ScriptSets))]
  public void ShippedScripts_CompileWithSupportedExposedFields(string set)
  {
    var result = ScriptCompiler.Compile(FilesForSet(set), debug: false);

    Assert.True(result.Success, $"Set '{set}' failed to compile:{Environment.NewLine}{Describe(result)}");
    Assert.Empty(result.DuplicateMessages);
    Assert.Empty(result.Warnings.Where(w => w.Id is "CS0612" or "CS0618").Select(w => w.ToString()));
    Assert.Empty(UnsupportedFields(result.Assembly!));
  }

  // A user's global type of the same name wins over `using ScriptBridge`, and one error fails every script.
  [Theory]
  [InlineData("public enum Collision { None }")]
  [InlineData("public class Collision { }")]
  public void ShippedScripts_CompileBesideAUsersOwnCollisionType(string declaration)
  {
    var files = BuiltInFiles().Append(Write("Collision.cs", declaration + "\n")).ToArray();

    var result = ScriptCompiler.Compile(files, debug: false);

    Assert.True(result.Success, Describe(result));
  }

  [Fact]
  public void SyntaxOrTypeError_FailsAndIsReported()
  {
    var good = Write("Good.cs", "using ScriptBridge;\npublic class Good : ScriptBase { }\n");
    var bad = Write("Bad.cs", "using ScriptBridge;\npublic class Bad : ScriptBase { int x = \"text\"; }\n");

    Assert.True(ScriptCompiler.Compile(new[] { good }, debug: false).Success);

    var result = ScriptCompiler.Compile(new[] { good, bad }, debug: false);

    Assert.False(result.Success);
    Assert.Null(result.Assembly);
    Assert.Contains(result.Errors, e => e.ToString().Contains("Bad.cs"));
  }

  [Fact]
  public void SameClassInTwoFiles_FailsNamingBothFiles()
  {
    var a = Write("A.cs", "using ScriptBridge;\npublic class Dup : ScriptBase { }\n");
    var b = Write("B.cs", "using ScriptBridge;\npublic class Dup : ScriptBase { }\n");

    var result = ScriptCompiler.Compile(new[] { a, b }, debug: false);

    Assert.False(result.Success);
    var message = Assert.Single(result.DuplicateMessages);
    Assert.Contains("'Dup'", message);
    Assert.Contains(a, message);
    Assert.Contains(b, message);
  }

  [Fact]
  public void SameNameInDifferentNamespaces_FailsNamingBothFiles()
  {
    var a = Write("A.cs", "using ScriptBridge;\nnamespace A { public class Foo : ScriptBase { } }\n");
    var b = Write("B.cs", "using ScriptBridge;\nnamespace B { public class Foo : ScriptBase { } }\n");

    var result = ScriptCompiler.Compile(new[] { a, b }, debug: false);

    Assert.Empty(result.Errors);
    Assert.False(result.Success);
    var message = Assert.Single(result.DuplicateMessages);
    Assert.Contains("'Foo'", message);
    Assert.Contains(a, message);
    Assert.Contains(b, message);
  }

  [Fact]
  public void SameNameInTwoNamespacesOfOneFile_Fails()
  {
    var a = Write("A.cs",
      "using ScriptBridge;\nnamespace A { public class Foo : ScriptBase { } }\n" +
      "namespace B { public class Foo : ScriptBase { } }\n");

    var result = ScriptCompiler.Compile(new[] { a }, debug: false);

    Assert.False(result.Success);
    var message = Assert.Single(result.DuplicateMessages);
    Assert.Contains(a, message);
  }

  [Fact]
  public void PartialClassesInDifferentNamespaces_Fail()
  {
    var a = Write("A.cs", "using ScriptBridge;\nnamespace A { public partial class Foo : ScriptBase { } }\n");
    var b = Write("B.cs", "using ScriptBridge;\nnamespace B { public partial class Foo : ScriptBase { } }\n");

    var result = ScriptCompiler.Compile(new[] { a, b }, debug: false);

    Assert.False(result.Success);
    Assert.Single(result.DuplicateMessages);
  }

  [Fact]
  public void PartialClassInOneNamespaceAcrossFiles_Compiles()
  {
    var a = Write("A.cs", "using ScriptBridge;\nnamespace A { public partial class Foo : ScriptBase { } }\n");
    var b = Write("B.cs", "namespace A { public partial class Foo { public int V = 1; } }\n");

    var result = ScriptCompiler.Compile(new[] { a, b }, debug: false);

    Assert.True(result.Success, Describe(result));
  }

  [Fact]
  public void PartialClassAcrossFiles_Compiles()
  {
    var a = Write("A.cs", "using ScriptBridge;\npublic partial class Split : ScriptBase { }\n");
    var b = Write("B.cs", "public partial class Split { public int Value = 1; }\n");

    var result = ScriptCompiler.Compile(new[] { a, b }, debug: false);

    Assert.True(result.Success, Describe(result));
    Assert.Empty(result.DuplicateMessages);
  }

  [Fact]
  public void ExposedFieldTypes_UnsupportedIsReportedAndSupportedIsNot()
  {
    var supported = Write("Supported.cs",
      "using System.Numerics;\nusing ScriptBridge;\n" +
      "public class Supported : ScriptBase\n{\n" +
      "  [ExposeToEditor(\"F\")] private float m_f;\n" +
      "  [ExposeToEditor(\"I\")] private int m_i;\n" +
      "  [ExposeToEditor(\"B\")] private bool m_b;\n" +
      "  [ExposeToEditor(\"S\")] private string m_s = \"\";\n" +
      "  [ExposeToEditor(\"V\")] private Vector3 m_v;\n" +
      "}\n");
    var unsupported = Write("Unsupported.cs",
      "using ScriptBridge;\npublic class Unsupported : ScriptBase\n{\n" +
      "  [ExposeToEditor(\"X\")] private double m_x;\n}\n");

    var okResult = ScriptCompiler.Compile(new[] { supported }, debug: false);
    Assert.True(okResult.Success, Describe(okResult));
    Assert.Empty(UnsupportedFields(okResult.Assembly!));

    var badResult = ScriptCompiler.Compile(new[] { supported, unsupported }, debug: false);
    Assert.True(badResult.Success, Describe(badResult));
    var fields = UnsupportedFields(badResult.Assembly!);
    Assert.Equal(new[] { "Unsupported.m_x: Double" }, fields);
  }
}
