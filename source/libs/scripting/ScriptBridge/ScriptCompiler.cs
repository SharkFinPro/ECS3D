using System;
using System.Collections.Generic;
using System.IO;
using System.Linq;
using System.Reflection;
using System.Text;
using Microsoft.CodeAnalysis;
using Microsoft.CodeAnalysis.CSharp;
using Microsoft.CodeAnalysis.CSharp.Syntax;
using Microsoft.CodeAnalysis.Emit;
using Microsoft.CodeAnalysis.Text;

namespace ScriptBridge;

internal sealed class ScriptCompileResult
{
    public bool Success { get; init; }
    public IReadOnlyList<Diagnostic> Errors { get; init; } = Array.Empty<Diagnostic>();
    public IReadOnlyList<Diagnostic> Warnings { get; init; } = Array.Empty<Diagnostic>();
    public IReadOnlyList<string> DuplicateMessages { get; init; } = Array.Empty<string>();
    public byte[]? Assembly { get; init; }
    // The portable PDB that goes with Assembly.
    public byte[]? Symbols { get; init; }
}

internal static class ScriptCompiler
{
    // The encoding is what lets Roslyn write debug information for the tree.
    internal static SourceText ReadSource(string path)
    {
        using var fs = new FileStream(
            path,
            FileMode.Open,
            FileAccess.Read,
            FileShare.ReadWrite | FileShare.Delete
        );

        return SourceText.From(fs, Encoding.UTF8);
    }

    // Stack traces name the tree's path, so a relative one is resolved. A qualified path is kept as given.
    private static SyntaxTree ParseFile(string path) =>
        CSharpSyntaxTree.ParseText(ReadSource(path),
                                   path: Path.IsPathFullyQualified(path) ? path : Path.GetFullPath(path));

    // debug leaves the code unoptimized for a debugger. Symbols are emitted either way.
    internal static ScriptCompileResult Compile(IReadOnlyList<string> sourceFiles, bool debug)
    {
        var syntaxTrees = sourceFiles.Select(ParseFile).ToArray();

        var duplicates = FindDuplicateClasses(syntaxTrees);

        var compilation = CSharpCompilation.Create(
            assemblyName: "UserScripts_" + Guid.NewGuid().ToString("N")[..8],
            syntaxTrees: syntaxTrees,
            references: Directory.GetFiles(Path.GetDirectoryName(typeof(object).Assembly.Location)!, "*.dll")
                            .Where(dll => {
                                try { System.Reflection.AssemblyName.GetAssemblyName(dll); return true; }
                                catch { return false; }
                            })
                            .Select(dll => (MetadataReference)MetadataReference.CreateFromFile(dll))
                            .Append(MetadataReference.CreateFromFile(typeof(ScriptBase).Assembly.Location))
                            .ToArray(),
            options: new CSharpCompilationOptions(
                OutputKind.DynamicallyLinkedLibrary,
                optimizationLevel: debug ? OptimizationLevel.Debug : OptimizationLevel.Release,
                nullableContextOptions: NullableContextOptions.Enable));

        using var ms = new MemoryStream();
        using var symbols = new MemoryStream();
        var emit = compilation.Emit(ms, symbols,
            options: new EmitOptions(debugInformationFormat: DebugInformationFormat.PortablePdb));

        return new ScriptCompileResult
        {
            Success = emit.Success && duplicates.Count == 0,
            Errors = emit.Diagnostics.Where(d => d.Severity == DiagnosticSeverity.Error).ToList(),
            Warnings = emit.Diagnostics.Where(d => d.Severity == DiagnosticSeverity.Warning).ToList(),
            DuplicateMessages = duplicates,
            Assembly = emit.Success ? ms.ToArray() : null,
            Symbols = emit.Success ? symbols.ToArray() : null
        };
    }

    // Scripts are looked up by simple class name, so two distinct types sharing one are ambiguous, whatever
    // their namespaces or files. Partial declarations of one qualified name are one type.
    private static List<string> FindDuplicateClasses(IEnumerable<SyntaxTree> trees)
    {
        var declarations = trees
            .SelectMany(tree => tree.GetRoot().DescendantNodes().OfType<ClassDeclarationSyntax>()
                .Where(c => c.Parent is not TypeDeclarationSyntax)
                .Select(c => (name: c.Identifier.Text, qualified: QualifiedName(c), file: tree.FilePath,
                              isPartial: c.Modifiers.Any(m => m.IsKind(SyntaxKind.PartialKeyword)))))
            .ToList();

        var messages = new List<string>();
        foreach (var byName in declarations.GroupBy(d => d.name).OrderBy(g => g.Key, StringComparer.Ordinal))
        {
            var types = byName.GroupBy(d => d.qualified).ToList();
            var splitAcrossFiles = types.Any(t => t.Select(d => d.file).Distinct().Count() > 1 &&
                                                  !t.All(d => d.isPartial));
            if (types.Count < 2 && !splitAcrossFiles)
            {
                continue;
            }

            var files = byName.Select(d => d.file).Distinct().ToList();
            var joined = files.Count == 1
                ? files[0]
                : files.Count == 2
                    ? $"{files[0]} and {files[1]}"
                    : string.Join(", ", files.Take(files.Count - 1)) + " and " + files[^1];
            messages.Add($"Duplicate script class '{byName.Key}' in {joined}");
        }

        return messages;
    }

    private static string QualifiedName(ClassDeclarationSyntax declaration)
    {
        var namespaces = declaration.Ancestors().OfType<BaseNamespaceDeclarationSyntax>()
            .Select(n => n.Name.ToString())
            .Reverse();
        return string.Join(".", namespaces.Append(declaration.Identifier.Text));
    }

    // [ExposeToEditor] fields on script types whose type the editor cannot show; Bridge silently skips them.
    internal static IEnumerable<(Type scriptType, FieldInfo field)> UnsupportedExposedFields(Assembly assembly)
    {
        foreach (var type in assembly.GetTypes().Where(t => t.IsSubclassOf(typeof(ScriptInstance))))
        {
            var fields = type.GetFields(BindingFlags.Instance | BindingFlags.Public | BindingFlags.NonPublic |
                                        BindingFlags.DeclaredOnly);
            foreach (var field in fields)
            {
                if (field.GetCustomAttribute<ExposeToEditorAttribute>() != null &&
                    Bridge.MapTypeName(field.FieldType) == null)
                {
                    yield return (type, field);
                }
            }
        }
    }
}
