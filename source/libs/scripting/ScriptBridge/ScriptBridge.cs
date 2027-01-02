using System;
using System.Collections.Generic;
using System.Diagnostics.CodeAnalysis;
using System.IO;
using System.Linq;
using System.Numerics;
using System.Reflection;
using System.Runtime.InteropServices;
using System.Runtime.Loader;
using System.Text.Json;
using System.Text.Json.Serialization;
using Microsoft.CodeAnalysis;
using Microsoft.CodeAnalysis.CSharp;

namespace ScriptBridge;

public static class Bridge
{
    private static IReadOnlyList<string> _scriptDirs = Array.Empty<string>();
    private static ScriptContext? _ctx;
    private static bool _compiled;
    // Set at init and used by every reload after it.
    private static bool _debug;

    private static readonly Dictionary<string, ScriptInstance> _instances = new();
    internal static string Key(string uuid, string className) => $"{uuid}_{className}";

    // A script that throws once must not take the process down, and must not spam the log every tick
    // after that (see HandleThrow for the classes that opt to keep running). Once a key is here, every entry
    // point below skips it silently instead of calling in; reloadScripts and detachScript are the only places
    // that clear it, since those are the only ways a faulted script's code can change or go away.
    private static readonly HashSet<string> _faulted = new();

    // Keys whose preview has reported a throw, so a dragged field does not flood the log.
    private static readonly HashSet<string> _previewReported = new();

    private static readonly EventChannel _events = new(
        ownerKey => _faulted.Contains(ownerKey),
        (ownerKey, eventName, ex) =>
        {
            var split = ownerKey.IndexOf('_');
            HandleThrow(ownerKey, split < 0 ? ownerKey : ownerKey[..split], split < 0 ? "" : ownerKey[(split + 1)..],
                        $"a handler for event '{eventName}'", "event handlers", ex);
        });

    internal static EventChannel Events => _events;

    private static readonly ExceptionContinuation _continuation = new();

    internal static ExceptionContinuation Continuation => _continuation;

    // A throw from a script ends here: the script is stopped unless its class opts to keep running.
    private static void HandleThrow(string key, string uuid, string className, string methodName, Exception ex) =>
        HandleThrow(key, uuid, className, methodName, methodName, ex);

    // reportKey is what the log is rate limited by, so it must be bounded by the class, unlike an event name.
    private static void HandleThrow(string key, string uuid, string className, string methodName, string reportKey,
                                    Exception ex)
    {
        if (!_faulted.Contains(key) && _instances.TryGetValue(key, out var instance) &&
            _continuation.TryContinue(instance, uuid, className, methodName, reportKey, ex))
        {
            return;
        }

        StopFaulted(key, uuid, className, methodName, ex);
    }

    private static void StopFaulted(string key, string uuid, string className, string methodName, Exception ex)
    {
        _faulted.Add(key);
        TickHandles.Silence(key);
        ReportFault(uuid, className, methodName, ex);
    }

    // Log.error can itself throw (its fallback writes to Console.Error, which can be a closed/redirected
    // handle in a service context), and that must not escape any further than the fault it was reporting
    // would have. Best effort only - if this fails too there is nothing left to do without risking the
    // same escape again.
    internal static void SafeWriteError(string message)
    {
        try
        {
            Log.error(message);
        }
        catch
        {
        }
    }

    // Reading ex.Message/ex.StackTrace can itself throw - a user script can throw a custom Exception
    // subclass with a hostile override - so the message is built in its own try and falls back to a
    // hardcoded string that touches nothing on the exception if that happens.
    private static void ReportFault(string uuid, string className, string methodName, Exception ex)
    {
        // A constructor or field initializer run through Activator throws wrapped.
        var thrown = ex is TargetInvocationException { InnerException: { } inner } ? inner : ex;

        string message;
        try
        {
            message = $"Script '{className}' on object {uuid} threw in {methodName}; the script has been stopped.\n" +
                      $"{thrown.GetType().Name}: {thrown.Message}\n{thrown.StackTrace}";
        }
        catch
        {
            message = $"Script '{className}' on object {uuid} threw in {methodName}, and the exception " +
                      "could not be described; the script has been stopped.";
        }

        SafeWriteError(message);
        ScriptFaults.Report(uuid, className, methodName, Describe(thrown));
    }

    private static string Describe(Exception ex)
    {
        try
        {
            return $"{ex.GetType().Name}: {ex.Message}";
        }
        catch
        {
            // A hostile Message override; the type name alone still says something.
            return ex.GetType().Name;
        }
    }

    // Same reporting shape as ReportFault, worded for reloadScripts()'s stop-everything sweep: the script
    // isn't being marked faulted here (reloadScripts clears _faulted right after), it's just being told
    // about instead of silently swallowed the way this line used to.
    private static void ReportReloadCleanupFault(string uuid, string className, Exception ex)
    {
        string message;
        try
        {
            message = $"Script '{className}' on object {uuid} threw in stop() during reload cleanup; " +
                      $"continuing the reload.\n{ex.GetType().Name}: {ex.Message}\n{ex.StackTrace}";
        }
        catch
        {
            message = $"Script '{className}' on object {uuid} threw in stop() during reload cleanup, and " +
                      "the exception could not be described; continuing the reload.";
        }

        SafeWriteError(message);
    }

    // Runs a user-script call under the fault gate: skipped if this instance already faulted, and a caught
    // exception goes to HandleThrow. Returns whether the action actually ran. bypassFaultGate lets a caller
    // run its own cleanup even on an already-faulted instance (stop() needs this - see its call site).
    internal static bool RunGuarded(string uuid, string className, string methodName, Action action,
                                    bool bypassFaultGate = false) =>
        RunKeyed(Key(uuid, className), uuid, className, methodName, action, bypassFaultGate);

    private static bool RunKeyed(string key, string uuid, string className, string methodName, Action action,
                                 bool bypassFaultGate)
    {
        if (!bypassFaultGate && _faulted.Contains(key))
        {
            return false;
        }

        try
        {
            action();
            return true;
        }
        catch (Exception ex)
        {
            HandleThrow(key, uuid, className, methodName, ex);
            return false;
        }
    }

    // Same as RunGuarded, for the field getters, which hand back a value. fallback is whatever the caller
    // already treats as "no result". A throw is always a fault, or the fallback would replace the stored value.
    internal static T RunGuarded<T>(string uuid, string className, string methodName, Func<T> func, T fallback)
    {
        var key = Key(uuid, className);
        if (_faulted.Contains(key))
        {
            return fallback;
        }

        try
        {
            return func();
        }
        catch (Exception ex)
        {
            StopFaulted(key, uuid, className, methodName, ex);
            return fallback;
        }
    }

    // Script-to-script access. An object can carry several scripts (one per class), so a script is
    // addressed by type (FindScript<T>), by class name (TryFindScript, which hands back a ScriptHandle),
    // or enumerated for the untyped case (FindScripts). Purely a view over the live instances - exposed
    // to user scripts through ScriptBase.getScript<T>/getScripts and World.tryGetScript.
    // Faulted instances are excluded: handing one out would let a sibling script call into it directly,
    // bypassing the fault gate, and a throw from that call would fault the wrong script (the caller).
    // A typed instance is still called without the gate; ScriptHandle.tryInvoke is the gated route.
    internal static T? FindScript<T>(string uuid) where T : ScriptBase =>
        FindObjectScripts(uuid).OfType<T>().FirstOrDefault();

    internal static bool TryFindScript<T>(string uuid, out T script) where T : ScriptBase
    {
        var found = FindScript<T>(uuid);
        script = found!;
        return found != null;
    }

    internal static bool TryFindScript(string uuid, string className, out ScriptHandle handle)
    {
        var key = Key(uuid, className);
        if (_faulted.Contains(key) || !_instances.TryGetValue(key, out var found) ||
            found is not ScriptBase instance || instance.EntityId != uuid)
        {
            handle = null!;
            return false;
        }

        handle = new ScriptHandle(uuid, className, instance);
        return true;
    }

    // True only while this exact instance is still the one registered under its key and has not faulted,
    // so a handle kept across a detach, a re-attach or a reload reads as dead.
    internal static bool IsLive(string uuid, string className, ScriptInstance instance)
    {
        var key = Key(uuid, className);
        return !_faulted.Contains(key) &&
               _instances.TryGetValue(key, out var current) &&
               ReferenceEquals(current, instance);
    }

    internal static void AddInstance(string uuid, string className, ScriptInstance instance)
    {
        var key = Key(uuid, className);
        if (_instances.TryGetValue(key, out var previous) && !ReferenceEquals(previous, instance))
        {
            _events.removeOwner(key);
        }

        instance.OwnerId = uuid;
        _instances[key] = instance;
        TickHandles.Add(uuid, className, key, instance);
    }

    internal static void RemoveInstance(string uuid, string className)
    {
        var key = Key(uuid, className);
        _instances.Remove(key);
        TickHandles.Remove(key);
        _events.removeOwner(key);

        // A removed script is gone regardless of fault state; clear it so a later re-add of the same
        // uuid/class gets a clean slate instead of being skipped forever.
        _faulted.Remove(key);
        _previewReported.Remove(key);
    }

    // Methods a script may drive from another script by name: public instance methods the target's own
    // type adds. The lifecycle and event virtuals (and object's members) stay with ScriptSystem,
    // even when the target overrides them - GetBaseDefinition finds where the slot was first declared.
    private static bool IsInvokableFromScript(MethodInfo method)
    {
        if (method.IsGenericMethodDefinition || method.IsSpecialName)
        {
            return false;
        }

        var root = method.GetBaseDefinition().DeclaringType;
        return root != typeof(ScriptInstance) && root != typeof(ScriptBase) && root != typeof(SceneScript) &&
               root != typeof(object);
    }

    private static bool AcceptsArgument(Type parameterType, object? argument)
    {
        if (parameterType.IsByRef)
        {
            return false;
        }

        if (argument == null)
        {
            return !parameterType.IsValueType || Nullable.GetUnderlyingType(parameterType) != null;
        }

        return parameterType.IsInstanceOfType(argument);
    }

    // Invokes a public method on another script's instance by name, under the target's fault gate: a
    // throw is the target's (not the caller's) and returns false. A name that matches no method, or
    // more than one for these arguments, is a caller mistake - warned about, not a fault.
    internal static bool TryInvokeScript(string uuid, string className, ScriptInstance instance, string methodName,
                                         object?[] args, out object? result)
    {
        result = null;
        if (!IsLive(uuid, className, instance))
        {
            return false;
        }

        var candidates = instance.GetType()
            .GetMethods(BindingFlags.Instance | BindingFlags.Public)
            .Where(m => m.Name == methodName && IsInvokableFromScript(m))
            .Where(m =>
            {
                var parameters = m.GetParameters();
                return parameters.Length == args.Length &&
                       parameters.Select((p, i) => AcceptsArgument(p.ParameterType, args[i])).All(ok => ok);
            })
            .ToArray();

        if (candidates.Length != 1)
        {
            Log.warn($"Script '{className}' on object {uuid}: {(candidates.Length == 0 ? "no" : "more than one")} " +
                     $"invokable method '{methodName}' takes {args.Length} argument(s) of those types.");
            return false;
        }

        try
        {
            result = candidates[0].Invoke(instance, args);
            return true;
        }
        catch (Exception ex)
        {
            HandleThrow(Key(uuid, className), uuid, className, methodName,
                        ex is TargetInvocationException { InnerException: { } inner } ? inner : ex);
            result = null;
            return false;
        }
    }

    // Scans every live scene script; ScriptSystem detaches the outgoing scene's on switch/stop, so only the
    // current scene's are found.
    // The live scene script assignable to T. A subclass and its base can both be attached, so an exact T
    // wins and otherwise the first match by key order keeps the answer deterministic. Faulted ones are
    // excluded for the same reason as in FindScript.
    internal static T? FindSceneScript<T>() where T : SceneScript
    {
        var matches = _instances
            .Where(kvp => !_faulted.Contains(kvp.Key))
            .OrderBy(kvp => kvp.Key, StringComparer.Ordinal)
            .Select(kvp => kvp.Value)
            .OfType<T>()
            .ToList();
        return matches.FirstOrDefault(script => script.GetType() == typeof(T)) ?? matches.FirstOrDefault();
    }

    internal static IReadOnlyList<ScriptBase> FindScripts(string uuid) => FindObjectScripts(uuid).ToList();

    // Scene scripts live in the same table under the scene's uuid, so an object lookup must never see one.
    private static IEnumerable<ScriptBase> FindObjectScripts(string uuid) =>
        _instances
            .Where(kvp => !_faulted.Contains(kvp.Key))
            .Select(kvp => kvp.Value)
            .OfType<ScriptBase>()
            .Where(script => script.EntityId == uuid);

    // The native side joins the directories with '\n' into one string. A newline is
    // legal in a POSIX name but no realistic path holds one; such a path is skipped. The first directory is
    // the built-in scripts; the rest are optional, such as a project's own. debug is 1 to compile unoptimized.
    [UnmanagedCallersOnly]
    public static void init(IntPtr scriptDirsPtr, byte debug)
    {
        var joined = Marshal.PtrToStringUTF8(scriptDirsPtr)
                     ?? throw new ArgumentNullException(nameof(scriptDirsPtr));
        Initialize(joined.Split('\n', StringSplitOptions.RemoveEmptyEntries), debug != 0);
    }

    internal static void Initialize(string scriptDir) => Initialize(new[] { scriptDir });

    internal static void Initialize(IReadOnlyList<string> scriptDirs) => Initialize(scriptDirs, debug: false);

    internal static void Initialize(IReadOnlyList<string> scriptDirs, bool debug)
    {
        _scriptDirs = scriptDirs.ToArray();
        _debug = debug;

        Log.info($"Script directories: {string.Join(", ", _scriptDirs)}");
        var reinitializing = _ctx is not null || _compiled;
        if (!TryCompile(out var compiled))
        {
            if (reinitializing)
            {
                Log.error("The previous scripts keep running.");
            }
        }
        else
        {
            _compiled = true;
            if (compiled is not null)
            {
                if (_ctx is not null)
                {
                    SwapContext(compiled);
                }
                else
                {
                    _ctx = compiled;
                }
            }
        }
    }

    // Stops and drops every instance, fault and event subscription, then makes next the loaded context and unloads
    // the previous one.
    private static void SwapContext(ScriptContext? next)
    {
        foreach (var instance in _instances.Values)
        {
            try
            {
                instance.stop();
            }
            catch (Exception ex)
            {
                ReportReloadCleanupFault(instance.OwnerId, instance.GetType().Name, ex);
            }
        }

        _instances.Clear();
        TickHandles.Clear();
        _faulted.Clear();
        _previewReported.Clear();
        _events.clear();
        LostTransformWarning.reset();

        var previous = _ctx;
        _ctx = next;
        _compiled = true;
        previous?.Unload();

        GC.Collect();
        GC.WaitForPendingFinalizers();
    }

    // Returns 1 when the new scripts replaced the old ones, 0 when the previous scripts were kept.
    [UnmanagedCallersOnly]
    public static byte reloadScripts() => Reload() ? (byte)1 : (byte)0;

    // Compiles first and swaps only on success: a failed compile leaves the running instances, faults,
    // event subscriptions and loaded types untouched, so the previous scripts keep running. A missing or
    // empty script directory is not a failure; it swaps to no scripts.
    internal static bool Reload()
    {
        ScriptContext? next;
        bool compiled;
        try
        {
            compiled = TryCompile(out next);
        }
        catch (Exception ex)
        {
            Log.error($"Reload failed: {ex.Message}");
            compiled = false;
            next = null;
        }

        if (!compiled)
        {
            Log.error("The previous scripts keep running.");
            return false;
        }

        SwapContext(next);

        return true;
    }

    internal static IReadOnlyList<string> LoadedScriptTypeNames =>
        _ctx?.ScriptTypes.Select(t => t.Name).ToList() ?? new List<string>();

    internal static Assembly? LoadedScriptAssembly => _ctx?.Assemblies.FirstOrDefault();

    // The loaded script class names, sorted and joined with newlines, for the server's script asset records. Caller
    // frees the result with freeString; null when no compile has succeeded yet.
    [UnmanagedCallersOnly]
    public static IntPtr getScriptClassNames() =>
        JoinedScriptClassNames() is { } joined ? Marshal.StringToCoTaskMemUTF8(joined) : IntPtr.Zero;

    // One "Name<tab>kind" line per class, kind being "scene" for a SceneScript and "object" otherwise, then
    // "<tab>preview" for a SceneScript that has a preview. Null until a compile has succeeded.
    internal static string? JoinedScriptClassNames() => !_compiled ? null :
        string.Join('\n', (_ctx?.ScriptTypes ?? Array.Empty<Type>())
            .OrderBy(type => type.Name, StringComparer.Ordinal)
            .Select(type => $"{type.Name}\t{(type.IsSubclassOf(typeof(SceneScript)) ? "scene" : "object")}" +
                            (HasPreview(type) ? "\tpreview" : "")));

    // Whether SceneScript.preview is overridden by the class or one it inherits from. A method that only hides it
    // does not count.
    private static bool HasPreview(Type type)
    {
        if (!type.IsSubclassOf(typeof(SceneScript)))
        {
            return false;
        }

        var preview = typeof(SceneScript).GetMethod(nameof(SceneScript.preview))!;
        for (var current = type; current != typeof(SceneScript); current = current.BaseType!)
        {
            if (current.GetMethods(BindingFlags.Instance | BindingFlags.Public | BindingFlags.DeclaredOnly)
                .Any(method => method.GetBaseDefinition() == preview))
            {
                return true;
            }
        }

        return false;
    }

    // Returns the static state to what a fresh process has, so tests do not leak into each other.
    internal static void ResetForTests()
    {
        _instances.Clear();
        TickHandles.Clear();
        _faulted.Clear();
        _previewReported.Clear();
        _events.clear();
        LostTransformWarning.reset();
        _continuation.Clock = TimeProvider.System;
        _ctx?.Unload();
        _ctx = null;
        _compiled = false;
        _debug = false;
        _scriptDirs = Array.Empty<string>();
    }

    // Every .cs file under each existing directory, in directory order. A directory that is absent contributes
    // nothing: a project without scripts of its own is normal.
    // Files under bin, obj and dot-folders are skipped: an IDE project there generates sources of its own.
    internal static IReadOnlyList<string> CollectSourceFiles(IEnumerable<string> dirs) =>
        dirs.Where(Directory.Exists)
            .SelectMany(dir => Directory.EnumerateFiles(dir, "*.cs", SearchOption.AllDirectories)
                .Where(file => !IsInIgnoredFolder(dir, file)))
            .ToList();

    private static bool IsInIgnoredFolder(string root, string file)
    {
        var relative = Path.GetRelativePath(root, Path.GetDirectoryName(file)!);
        return relative != "." && relative.Split(Path.DirectorySeparatorChar, Path.AltDirectorySeparatorChar)
            .Any(part => part == "bin" || part == "obj" || part.StartsWith('.'));
    }

    // False when the sources failed to compile; true with a null context when there is nothing to compile.
    private static bool TryCompile(out ScriptContext? ctx)
    {
        ctx = null;

        if (_scriptDirs.Count > 0 && !Directory.Exists(_scriptDirs[0]))
        {
            Log.error($"Script directory not found: {_scriptDirs[0]}");
        }

        var sourceFiles = CollectSourceFiles(_scriptDirs);
        if (sourceFiles.Count == 0)
        {
            if (_scriptDirs.Count == 1 && !Directory.Exists(_scriptDirs[0]))
            {
                return true;
            }

            Log.warn("No .cs files found in script directories.");
            return true;
        }

        var mode = _debug ? "debug" : "optimized";
        Log.info($"Compiling {sourceFiles.Count} script file(s) ({mode}) from: " +
                 string.Join(", ", _scriptDirs.Where(Directory.Exists)));

        var result = ScriptCompiler.Compile(sourceFiles, _debug);

        logWarnings(result.Warnings);

        if (!result.Success)
        {
            Log.error("Compilation failed:");
            foreach (var message in result.DuplicateMessages)
            {
                Log.error($"    {message}");
            }
            foreach (var e in result.Errors)
            {
                Log.error($"    {e}");
            }
            return false;
        }

        Log.info("Compilation succeeded.");

        using var ms = new MemoryStream(result.Assembly!);
        using var symbols = new MemoryStream(result.Symbols!);
        ctx = new ScriptContext(ms, symbols);

        Log.info($"{ctx.ScriptTypes.Length} script type(s) available.");
        foreach (var t in ctx.ScriptTypes)
        {
            Log.info($"    + {t.Name}");
        }

        return true;
    }

    private const int MaxObsoleteWarnings = 10;

    // Calls to obsolete members are raised to warnings so their authors see them, a bounded number of them.
    internal static void logWarnings(IReadOnlyList<Diagnostic> warnings)
    {
        var obsolete = 0;
        foreach (var diag in warnings)
        {
            if (diag.Id is not ("CS0612" or "CS0618"))
            {
                Log.info($"    {diag}");
            }
            else if (++obsolete <= MaxObsoleteWarnings)
            {
                Log.warn($"    {diag}");
            }
        }

        if (obsolete > MaxObsoleteWarnings)
        {
            Log.warn($"    {obsolete - MaxObsoleteWarnings} more calls to obsolete members were not listed.");
        }
    }

    [UnmanagedCallersOnly]
    public static IntPtr getExposedFields(IntPtr uuidPtr, IntPtr classNamePtr)
    {
        var uuid = Marshal.PtrToStringUTF8(uuidPtr)!;
        var className = Marshal.PtrToStringUTF8(classNamePtr)!;
        var key = Key(uuid, className);
        if (_faulted.Contains(key) || !_instances.TryGetValue(key, out var instance))
        {
            return Marshal.StringToCoTaskMemUTF8("[]");
        }

        try
        {
            return Marshal.StringToCoTaskMemUTF8(BuildExposedFieldsJson(instance));
        }
        catch (Exception ex)
        {
            // Always a fault: a script that stayed healthy would have its stored fields replaced by the defaults.
            StopFaulted(key, uuid, className, nameof(getExposedFields), ex);
            return Marshal.StringToCoTaskMemUTF8("[]");
        }
    }

    // The reflection + JSON side of getExposedFields, pulled out of the [UnmanagedCallersOnly] entry
    // point so it is reachable without an IntPtr uuid/className pair or a live _instances entry.
    private static readonly JsonSerializerOptions OmitNullOptions = new()
    {
        DefaultIgnoreCondition = JsonIgnoreCondition.WhenWritingNull
    };

    internal static string BuildExposedFieldsJson(object instance)
    {
        var fields = SupportedExposedFields(instance)
            .Select(f => DescribeField(f, MapTypeName(f.FieldType)!))
            .ToArray();

        return JsonSerializer.Serialize(fields, OmitNullOptions);
    }

    // Everything but name, type and formerNames is copied into the saved field entry as it is.
    private static FieldDescription DescribeField(FieldInfo field, string type)
    {
        var element = ScriptFieldComposite.ElementType(field.FieldType);
        var value = element == null
                    ? DescribeValue(field, field.FieldType, type)
                    : new FieldDescription
                      {
                          type = type, element = DescribeValue(field, element, MapTypeName(element)!)
                      };

        return value with
        {
            name        = field.Name,
            displayName = field.GetCustomAttribute<ExposeToEditorAttribute>()?.DisplayName ?? field.Name,
            tooltip     = NullIfEmpty(field.GetCustomAttribute<TooltipAttribute>()?.Text),
            header      = NullIfEmpty(field.GetCustomAttribute<HeaderAttribute>()?.Text),
            hidden      = TrueOrNull(field.IsDefined(typeof(HideInInspectorAttribute))),
            formerNames = FormerNames(field)
        };
    }

    // What a value of the type holds, marked up by the attributes of the field it belongs to.
    private static FieldDescription DescribeValue(FieldInfo field, Type valueType, string type)
    {
        var (min, max) = RangeBounds(field, type);
        var asset = AssetKind(field, type);

        return new FieldDescription
        {
            type    = type,
            asset   = asset,
            @object = TrueOrNull(type == "string" && asset == null &&
                                 field.IsDefined(typeof(ObjectReferenceAttribute))),
            color   = TrueOrNull(type == "vector3" && field.IsDefined(typeof(ColorAttribute))),
            options = type == "enum" ? ScriptFieldJson.EnumOptions(valueType) : null,
            min     = min,
            max     = max,
            fields  = type == "struct"
                      ? ScriptFieldComposite.Members(valueType)
                          .Select(m => DescribeField(m, MapTypeName(m.FieldType)!)).ToArray()
                      : null
        };
    }

    private static string? AssetKind(FieldInfo field, string type) =>
        type == "string" ? field.GetCustomAttributes<AssetReferenceAttribute>().FirstOrDefault()?.Asset : null;

    private static bool? TrueOrNull(bool value) => value ? true : null;

    private static string[]? FormerNames(FieldInfo field)
    {
        var names = field.GetCustomAttributes<FormerNameAttribute>()
            .Select(a => a.Name)
            .Where(n => !string.IsNullOrEmpty(n))
            .ToArray();
        return names.Length > 0 ? names : null;
    }

    // The property names are the keys of the saved field entry; nulls are left out.
    private sealed record FieldDescription
    {
        public string? name { get; init; }
        public string? displayName { get; init; }
        public string? type { get; init; }
        public string? asset { get; init; }
        public bool? @object { get; init; }
        public bool? color { get; init; }
        public string[]? options { get; init; }
        public object? min { get; init; }
        public object? max { get; init; }
        public string? tooltip { get; init; }
        public string? header { get; init; }
        public bool? hidden { get; init; }
        public string[]? formerNames { get; init; }
        public FieldDescription[]? fields { get; init; }
        public FieldDescription? element { get; init; }
    }

    private static string? NullIfEmpty(string? text) => string.IsNullOrEmpty(text) ? null : text;

    // The bounds to send for a [Range] field, both null when it has none that apply.
    private static (object? Min, object? Max) RangeBounds(FieldInfo field, string type)
    {
        var range = field.GetCustomAttribute<RangeAttribute>();
        if (range is null || !float.IsFinite(range.Min) || !float.IsFinite(range.Max) || range.Min > range.Max)
        {
            return (null, null);
        }

        if (type == "float")
        {
            return (range.Min, range.Max);
        }

        var min = Math.Ceiling((double)range.Min);
        var max = Math.Floor((double)range.Max);
        var fitsInt = min >= int.MinValue && max <= int.MaxValue && min <= max;
        return type == "int" && fitsInt ? ((int)min, (int)max) : (null, null);
    }

    // The [ExposeToEditor] fields of a supported type: what is listed, found, edited and carried into a preview.
    internal static IEnumerable<FieldInfo> SupportedExposedFields(object instance) =>
        ExposedFields(instance.GetType()).Where(f => MapTypeName(f.FieldType) != null);

    // Walks the bases because Type.GetFields omits their private fields. The most derived exposed field of a
    // name hides the others, even when its type is unsupported.
    private static IEnumerable<FieldInfo> ExposedFields(Type type)
    {
        var names = new HashSet<string>();
        for (var current = type; current != null && !IsEngineType(current); current = current.BaseType)
        {
            var declared = current.GetFields(BindingFlags.Instance | BindingFlags.Public | BindingFlags.NonPublic |
                                             BindingFlags.DeclaredOnly);
            foreach (var field in declared)
            {
                if (field.IsDefined(typeof(ExposeToEditorAttribute)) && names.Add(field.Name))
                {
                    yield return field;
                }
            }
        }
    }

    private static bool IsEngineType(Type type) =>
        type == typeof(ScriptBase) || type == typeof(SceneScript) || type == typeof(ScriptInstance);

    internal static bool TryReadSupportedExposedField(object instance, string fieldName, out object? value)
    {
        var field = FindExposedField(instance, fieldName);
        value = field?.GetValue(instance);
        return field != null;
    }

    [UnmanagedCallersOnly]
    public static void freeString(IntPtr ptr) => Marshal.FreeCoTaskMem(ptr);

    [UnmanagedCallersOnly]
    public static float getFieldFloat(IntPtr uuidPtr, IntPtr classNamePtr, IntPtr fieldNamePtr)
    {
        var uuid = Marshal.PtrToStringUTF8(uuidPtr)!;
        var className = Marshal.PtrToStringUTF8(classNamePtr)!;
        return RunGuarded(uuid, className, nameof(getFieldFloat),
            () => (float)(GetField(uuidPtr, classNamePtr, fieldNamePtr) ?? 0f), 0f);
    }

    [UnmanagedCallersOnly]
    public static int getFieldInt(IntPtr uuidPtr, IntPtr classNamePtr, IntPtr fieldNamePtr)
    {
        var uuid = Marshal.PtrToStringUTF8(uuidPtr)!;
        var className = Marshal.PtrToStringUTF8(classNamePtr)!;
        return RunGuarded(uuid, className, nameof(getFieldInt),
            () => (int)(GetField(uuidPtr, classNamePtr, fieldNamePtr) ?? 0), 0);
    }

    [UnmanagedCallersOnly]
    public static byte getFieldBool(IntPtr uuidPtr, IntPtr classNamePtr, IntPtr fieldNamePtr)
    {
        var uuid = Marshal.PtrToStringUTF8(uuidPtr)!;
        var className = Marshal.PtrToStringUTF8(classNamePtr)!;
        return RunGuarded(uuid, className, nameof(getFieldBool),
            () => (byte)(((bool)(GetField(uuidPtr, classNamePtr, fieldNamePtr) ?? false)) ? 1 : 0), (byte)0);
    }

    // Caller frees the result with freeString. A null string field or a missing instance reads as empty;
    // a faulted instance returns IntPtr.Zero, which the native side reads as empty too.
    [UnmanagedCallersOnly]
    public static IntPtr getFieldString(IntPtr uuidPtr, IntPtr classNamePtr, IntPtr fieldNamePtr)
    {
        var uuid = Marshal.PtrToStringUTF8(uuidPtr)!;
        var className = Marshal.PtrToStringUTF8(classNamePtr)!;
        return RunGuarded(uuid, className, nameof(getFieldString),
            () => StringFieldToCoTaskMem(GetField(uuidPtr, classNamePtr, fieldNamePtr)), IntPtr.Zero);
    }

    internal static IntPtr StringFieldToCoTaskMem(object? value) =>
        Marshal.StringToCoTaskMemUTF8(value as string ?? "");

    // Carries the field kinds with no entry points of their own (see ScriptFieldJson). The result is freed and
    // fails as getFieldString's does.
    [UnmanagedCallersOnly]
    public static IntPtr getFieldJson(IntPtr uuidPtr, IntPtr classNamePtr, IntPtr fieldNamePtr)
    {
        var uuid = Marshal.PtrToStringUTF8(uuidPtr)!;
        var className = Marshal.PtrToStringUTF8(classNamePtr)!;
        return RunGuarded(uuid, className, nameof(getFieldJson),
            () => Marshal.StringToCoTaskMemUTF8(
                TryFindField(uuidPtr, classNamePtr, fieldNamePtr, out var instance, out var field)
                    ? ScriptFieldJson.ToJson(field.FieldType, field.GetValue(instance))
                    : ""),
            IntPtr.Zero);
    }

    [UnmanagedCallersOnly]
    public static unsafe void getFieldVector3(IntPtr uuidPtr, IntPtr classNamePtr, IntPtr fieldNamePtr,
                                              float* x, float* y, float* z)
    {
        var uuid = Marshal.PtrToStringUTF8(uuidPtr)!;
        var className = Marshal.PtrToStringUTF8(classNamePtr)!;
        var v = RunGuarded(uuid, className, nameof(getFieldVector3),
            () => (Vector3)(GetField(uuidPtr, classNamePtr, fieldNamePtr) ?? Vector3.Zero), Vector3.Zero);
        *x = v.X;
        *y = v.Y;
        *z = v.Z;
    }

    private static object? GetField(IntPtr uuidPtr, IntPtr classNamePtr, IntPtr fieldNamePtr) =>
        TryFindField(uuidPtr, classNamePtr, fieldNamePtr, out var instance, out var field)
            ? ReadExposedField(instance, field.Name)
            : null;

    private static bool TryFindField(IntPtr uuidPtr, IntPtr classNamePtr, IntPtr fieldNamePtr,
                                     [NotNullWhen(true)] out object? instance,
                                     [NotNullWhen(true)] out FieldInfo? field)
    {
        var key = Key(Marshal.PtrToStringUTF8(uuidPtr)!, Marshal.PtrToStringUTF8(classNamePtr)!);
        field = null;
        instance = null;
        if (!_instances.TryGetValue(key, out var found))
        {
            return false;
        }

        instance = found;
        field = FindExposedField(found, Marshal.PtrToStringUTF8(fieldNamePtr)!);
        return field != null;
    }

    // Finds a listed field by name, shared by the read and write paths below - pulled out of
    // GetField/SetField so it is reachable without an IntPtr uuid/className pair or a live _instances
    // entry.
    internal static FieldInfo? FindExposedField(object instance, string fieldName) =>
        SupportedExposedFields(instance).FirstOrDefault(f => f.Name == fieldName);

    internal static object? ReadExposedField(object instance, string fieldName) =>
        FindExposedField(instance, fieldName)?.GetValue(instance);

    [UnmanagedCallersOnly]
    public static void setFieldFloat(IntPtr uuidPtr, IntPtr classNamePtr, IntPtr fieldNamePtr, float value)
    {
        var uuid = Marshal.PtrToStringUTF8(uuidPtr)!;
        var className = Marshal.PtrToStringUTF8(classNamePtr)!;
        RunGuarded(uuid, className, nameof(setFieldFloat), () => SetField(uuidPtr, classNamePtr, fieldNamePtr, value));
    }

    [UnmanagedCallersOnly]
    public static void setFieldInt(IntPtr uuidPtr, IntPtr classNamePtr, IntPtr fieldNamePtr, int value)
    {
        var uuid = Marshal.PtrToStringUTF8(uuidPtr)!;
        var className = Marshal.PtrToStringUTF8(classNamePtr)!;
        RunGuarded(uuid, className, nameof(setFieldInt), () => SetField(uuidPtr, classNamePtr, fieldNamePtr, value));
    }

    [UnmanagedCallersOnly]
    public static void setFieldBool(IntPtr uuidPtr, IntPtr classNamePtr, IntPtr fieldNamePtr, byte value)
    {
        var uuid = Marshal.PtrToStringUTF8(uuidPtr)!;
        var className = Marshal.PtrToStringUTF8(classNamePtr)!;
        RunGuarded(uuid, className, nameof(setFieldBool), () => SetField(uuidPtr, classNamePtr, fieldNamePtr, value != 0));
    }

    [UnmanagedCallersOnly]
    public static void setFieldString(IntPtr uuidPtr, IntPtr classNamePtr, IntPtr fieldNamePtr, IntPtr valuePtr)
    {
        var uuid = Marshal.PtrToStringUTF8(uuidPtr)!;
        var className = Marshal.PtrToStringUTF8(classNamePtr)!;
        RunGuarded(uuid, className, nameof(setFieldString),
            () => SetField(uuidPtr, classNamePtr, fieldNamePtr, Marshal.PtrToStringUTF8(valuePtr) ?? ""));
    }

    [UnmanagedCallersOnly]
    public static void setFieldVector3(IntPtr uuidPtr, IntPtr classNamePtr, IntPtr fieldNamePtr,
                                       float x, float y, float z)
    {
        var uuid = Marshal.PtrToStringUTF8(uuidPtr)!;
        var className = Marshal.PtrToStringUTF8(classNamePtr)!;
        RunGuarded(uuid, className, nameof(setFieldVector3),
            () => SetField(uuidPtr, classNamePtr, fieldNamePtr, new Vector3(x, y, z)));
    }

    [UnmanagedCallersOnly]
    public static void setFieldJson(IntPtr uuidPtr, IntPtr classNamePtr, IntPtr fieldNamePtr, IntPtr jsonPtr)
    {
        var uuid = Marshal.PtrToStringUTF8(uuidPtr)!;
        var className = Marshal.PtrToStringUTF8(classNamePtr)!;
        RunGuarded(uuid, className, nameof(setFieldJson),
            () => SetFieldFromJson(uuidPtr, classNamePtr, fieldNamePtr, Marshal.PtrToStringUTF8(jsonPtr) ?? ""));
    }

    [UnmanagedCallersOnly]
    public static void setSavedFieldJson(IntPtr uuidPtr, IntPtr classNamePtr, IntPtr fieldNamePtr, IntPtr jsonPtr)
    {
        var uuid = Marshal.PtrToStringUTF8(uuidPtr)!;
        var className = Marshal.PtrToStringUTF8(classNamePtr)!;
        RunGuarded(uuid, className, nameof(setSavedFieldJson),
            () => SetFieldFromJson(uuidPtr, classNamePtr, fieldNamePtr, Marshal.PtrToStringUTF8(jsonPtr) ?? "",
                                   saved: true));
    }

    private static void SetFieldFromJson(IntPtr uuidPtr, IntPtr classNamePtr, IntPtr fieldNamePtr, string json,
                                         bool saved = false)
    {
        if (!TryFindField(uuidPtr, classNamePtr, fieldNamePtr, out var instance, out var field))
        {
            return;
        }

        var live = field.GetValue(instance);
        var skipped = saved ? WarnOfSkippedPart(uuidPtr, classNamePtr, field) : null;
        if (!ScriptFieldJson.TryFromText(field.FieldType, json, out var value, live, skipped))
        {
            RefuseFieldEdit(uuidPtr, classNamePtr, field, "a value it cannot hold");
            return;
        }

        // Every edit writes all fields, so a list or object the script still holds is kept unless it changed.
        if (!ScriptFieldComposite.IsUnchanged(field.FieldType, live, value))
        {
            field.SetValue(instance, value);
        }
    }

    private static void SetField(IntPtr uuidPtr, IntPtr classNamePtr, IntPtr fieldNamePtr, object value)
    {
        if (!TryFindField(uuidPtr, classNamePtr, fieldNamePtr, out var instance, out var field))
        {
            return;
        }

        if (!TryConvertFieldValue(field.FieldType, value, out var converted))
        {
            RefuseFieldEdit(uuidPtr, classNamePtr, field, value.GetType().Name);
            return;
        }

        field.SetValue(instance, converted);
    }

    private static Action<string> WarnOfSkippedPart(IntPtr uuidPtr, IntPtr classNamePtr, FieldInfo field) =>
        part => Log.warn($"Script '{Marshal.PtrToStringUTF8(classNamePtr)}' on object " +
                         $"{Marshal.PtrToStringUTF8(uuidPtr)}: the saved value of {field.Name}{part} does not " +
                         "fit, so it keeps its default");

    // Bad input, not a script fault: a throw would reach RunGuarded, which faults the instance and skips every
    // later call for it.
    private static void RefuseFieldEdit(IntPtr uuidPtr, IntPtr classNamePtr, FieldInfo field, string got) =>
        Log.warn($"Refused a field edit on {Marshal.PtrToStringUTF8(uuidPtr)} " +
                 $"({Marshal.PtrToStringUTF8(classNamePtr)}): field '{field.Name}' is {field.FieldType.Name}, " +
                 $"got {got}");

    // Convert.ChangeType only handles IConvertible (float/int/bool); a struct like Vector3 arrives as the
    // field's own type already, so it is assigned directly rather than routed through ChangeType. Pulled
    // out of SetField so the conversion/refusal rule is reachable without an IntPtr uuid/className pair.
    internal static bool TryConvertFieldValue(Type fieldType, object value, out object? converted)
    {
        if (fieldType.IsInstanceOfType(value))
        {
            converted = value;
            return true;
        }

        // ChangeType would turn a string into a number or a number into a string; a string field takes
        // only a string and every other field refuses one.
        if (fieldType == typeof(string) || value is string)
        {
            converted = null;
            return false;
        }

        try
        {
            converted = Convert.ChangeType(value, fieldType);
            return true;
        }
        catch (Exception ex) when (ex is InvalidCastException or FormatException or OverflowException)
        {
            converted = null;
            return false;
        }
    }

    internal static string? MapTypeName(Type t) => SingleTypeName(t) ?? ScriptFieldComposite.TypeName(t);

    // The kinds a list element or a struct member can be.
    internal static string? SingleTypeName(Type t)
    {
        if (t == typeof(float))
        {
            return "float";
        }

        if (t == typeof(int))
        {
            return "int";
        }

        if (t == typeof(bool))
        {
            return "bool";
        }

        if (t == typeof(string))
        {
            return "string";
        }

        if (t == typeof(Vector3))
        {
            return "vector3";
        }

        if (t == typeof(Vector2))
        {
            return "vector2";
        }

        if (ScriptFieldJson.EnumOptions(t).Length > 0)
        {
            return "enum";
        }

        return null;
    }

    [UnmanagedCallersOnly]
    public static unsafe void registerScriptTickBindings(ScriptTickBindings bindings)
    {
        NativeBindings.ScriptTick = bindings;
    }

    [UnmanagedCallersOnly]
    public static unsafe void registerLogBindings(LogBindings bindings)
    {
        NativeBindings.Log = bindings;
    }

    [UnmanagedCallersOnly]
    public static unsafe void registerInputUtilsBindings(InputUtilsBindings bindings)
    {
        NativeBindings.InputUtils = bindings;
    }

    [UnmanagedCallersOnly]
    public static unsafe void registerRigidBodyBindings(RigidBodyBindings bindings)
    {
        NativeBindings.RigidBody = bindings;
    }

    [UnmanagedCallersOnly]
    public static unsafe void registerTransformBindings(TransformBindings bindings)
    {
        NativeBindings.Transform = bindings;
    }

    [UnmanagedCallersOnly]
    public static unsafe void registerWorldBindings(WorldBindings bindings)
    {
        NativeBindings.World = bindings;
    }

    [UnmanagedCallersOnly]
    public static unsafe void registerComponentOpsBindings(ComponentOpsBindings bindings)
    {
        NativeBindings.ComponentOps = bindings;
    }

    [UnmanagedCallersOnly]
    public static unsafe void registerCameraBindings(CameraBindings bindings)
    {
        NativeBindings.Camera = bindings;
    }

    [UnmanagedCallersOnly]
    public static unsafe void registerColliderBindings(ColliderBindings bindings)
    {
        NativeBindings.Collider = bindings;
    }

    [UnmanagedCallersOnly]
    public static unsafe void registerModelRendererBindings(ModelRendererBindings bindings)
    {
        NativeBindings.ModelRenderer = bindings;
    }

    [UnmanagedCallersOnly]
    public static unsafe void registerLightRendererBindings(LightRendererBindings bindings)
    {
        NativeBindings.LightRenderer = bindings;
    }

    [UnmanagedCallersOnly]
    public static unsafe void registerParticleEmitterBindings(ParticleEmitterBindings bindings)
    {
        NativeBindings.ParticleEmitter = bindings;
    }

    [UnmanagedCallersOnly]
    public static unsafe void registerAudioSourceBindings(AudioSourceBindings bindings)
    {
        NativeBindings.AudioSource = bindings;
    }

    [UnmanagedCallersOnly]
    public static unsafe void registerAudioListenerBindings(AudioListenerBindings bindings)
    {
        NativeBindings.AudioListener = bindings;
    }

    [UnmanagedCallersOnly]
    public static unsafe void registerEnvironmentBindings(EnvironmentBindings bindings)
    {
        NativeBindings.Environment = bindings;
    }

    [UnmanagedCallersOnly]
    public static unsafe void registerPostProcessingBindings(PostProcessingBindings bindings)
    {
        NativeBindings.PostProcessing = bindings;
    }

    [UnmanagedCallersOnly]
    public static unsafe void registerConstantMotionBindings(ConstantMotionBindings bindings)
    {
        NativeBindings.ConstantMotion = bindings;
    }

    [UnmanagedCallersOnly]
    public static unsafe void registerAnimatorBindings(AnimatorBindings bindings)
    {
        NativeBindings.Animator = bindings;
    }

    [UnmanagedCallersOnly]
    public static unsafe void registerScriptFaultBindings(ScriptFaultBindings bindings)
    {
        NativeBindings.ScriptFault = bindings;
    }

    [UnmanagedCallersOnly]
    public static unsafe void registerPlayerControllerBindings(PlayerControllerBindings bindings)
    {
        NativeBindings.PlayerController = bindings;
    }

    // Returns the new instance's tick handle, 0 when the class is missing or its
    // constructor threw.
    [UnmanagedCallersOnly]
    public static int attachScript(IntPtr uuidPtr, IntPtr classNamePtr)
    {
        var uuid = Marshal.PtrToStringUTF8(uuidPtr)!;
        var className = Marshal.PtrToStringUTF8(classNamePtr)!;
        return TryCreateInstance(_ctx?.FindType(className), uuid, className)
            ? TickHandles.Of(Key(uuid, className))
            : 0;
    }

    // Same contract as attachScript, for a scene: uuid is the scene's, and only a SceneScript is created.
    [UnmanagedCallersOnly]
    public static int attachSceneScript(IntPtr uuidPtr, IntPtr classNamePtr)
    {
        var uuid = Marshal.PtrToStringUTF8(uuidPtr)!;
        var className = Marshal.PtrToStringUTF8(classNamePtr)!;
        return TryCreateSceneInstance(_ctx?.FindType(className), uuid, className)
            ? TickHandles.Of(Key(uuid, className))
            : 0;
    }

    internal static bool TryCreateInstance(Type? type, string uuid, string className) =>
        TryCreate<ScriptBase>(type, uuid, className, nameof(attachScript));

    internal static bool TryCreateSceneInstance(Type? type, string uuid, string className) =>
        TryCreate<SceneScript>(type, uuid, className, nameof(attachSceneScript));

    // A type of the other kind is refused without a fault: it is a wrong attachment, not a failing script.
    private static bool TryCreate<TKind>(Type? type, string uuid, string className, string entryPoint)
        where TKind : ScriptInstance
    {
        if (type is null || !typeof(TKind).IsAssignableFrom(type))
        {
            return false;
        }

        // With no instance under the key, a fault left there is an earlier constructor's. This attempt runs and
        // reports afresh.
        if (!_instances.ContainsKey(Key(uuid, className)))
        {
            _faulted.Remove(Key(uuid, className));
        }

        // A throwing constructor (Activator.CreateInstance) is the same hazard as a throwing script
        // method, so it goes through the same fault gate even though no instance exists yet.
        return RunGuarded(uuid, className, entryPoint, () =>
        {
            var instance = (TKind)Activator.CreateInstance(type)!;
            instance.OwnerId = uuid;
            (instance as ScriptBase)?.initComponents();
            AddInstance(uuid, className, instance);
        });
    }

    // Calls preview on a fresh, unregistered copy of the attached scene script, carrying its exposed values. A
    // non-finite time asks for the script's previewStart; the time used is written back. A throw does not fault
    // the attached instance.
    internal static bool PreviewSceneScript(string uuid, string className, ref float time)
    {
        var key = Key(uuid, className);
        if (_faulted.Contains(key) || !_instances.TryGetValue(key, out var found) || found is not SceneScript attached)
        {
            return false;
        }

        try
        {
            if (!HasPreview(attached.GetType()))
            {
                return false;
            }

            var temporary = (SceneScript)Activator.CreateInstance(attached.GetType())!;
            temporary.OwnerId = uuid;
            foreach (var field in SupportedExposedFields(attached))
            {
                field.SetValue(temporary, ScriptFieldComposite.Copy(field.FieldType, field.GetValue(attached)));
            }

            var chosen = float.IsFinite(time) ? time : temporary.previewStart;
            time = float.IsFinite(chosen) ? Math.Clamp(chosen, 0.0f, 1.0f) : 0.0f;
            temporary.preview(time);
            _previewReported.Remove(key);
            return true;
        }
        catch (Exception ex)
        {
            if (_previewReported.Add(key))
            {
                ReportPreviewFault(uuid, className,
                                   ex is TargetInvocationException { InnerException: { } inner } ? inner : ex);
            }

            return false;
        }
    }

    private static void ReportPreviewFault(string uuid, string className, Exception ex)
    {
        string message;
        try
        {
            message = $"Scene script '{className}' in scene {uuid} threw during a preview.\n" +
                      $"{ex.GetType().Name}: {ex.Message}\n{ex.StackTrace}";
        }
        catch
        {
            message = $"Scene script '{className}' in scene {uuid} threw during a preview, and the exception " +
                      "could not be described.";
        }

        SafeWriteError(message);
    }

    [UnmanagedCallersOnly]
    public static unsafe byte previewSceneScript(IntPtr uuidPtr, IntPtr classNamePtr, float* time) =>
        PreviewSceneScript(Marshal.PtrToStringUTF8(uuidPtr)!, Marshal.PtrToStringUTF8(classNamePtr)!, ref *time)
            ? (byte)1
            : (byte)0;

    [UnmanagedCallersOnly]
    public static byte isScriptHealthy(IntPtr uuidPtr, IntPtr classNamePtr)
    {
        return IsHealthy(Marshal.PtrToStringUTF8(uuidPtr)!, Marshal.PtrToStringUTF8(classNamePtr)!) ? (byte)1 : (byte)0;
    }

    internal static bool IsHealthy(string uuid, string className)
    {
        var key = Key(uuid, className);
        return !_faulted.Contains(key) && _instances.ContainsKey(key);
    }

    [UnmanagedCallersOnly]
    public static void detachScript(IntPtr uuidPtr, IntPtr classNamePtr)
    {
        RemoveInstance(Marshal.PtrToStringUTF8(uuidPtr)!, Marshal.PtrToStringUTF8(classNamePtr)!);
    }

    [UnmanagedCallersOnly]
    public static void start(IntPtr uuidPtr, IntPtr classNamePtr)
    {
        var uuid = Marshal.PtrToStringUTF8(uuidPtr)!;
        var className = Marshal.PtrToStringUTF8(classNamePtr)!;
        if (_instances.TryGetValue(Key(uuid, className), out var instance))
        {
            RunGuarded(uuid, className, nameof(start), () => instance.start());
        }
    }

    [UnmanagedCallersOnly]
    public static void stop(IntPtr uuidPtr, IntPtr classNamePtr)
    {
        var uuid = Marshal.PtrToStringUTF8(uuidPtr)!;
        var className = Marshal.PtrToStringUTF8(classNamePtr)!;
        if (_instances.TryGetValue(Key(uuid, className), out var instance))
        {
            // Bypasses the fault gate: native ScriptSystem::stop calls this then unconditionally detaches,
            // so it is the one place a faulted instance's cleanup hook still has to run - otherwise
            // whatever it registered or allocated in start() leaks for the life of the process. The
            // instance is not removed from _instances or _faulted here; it stays resident until
            // detachScript runs the normal cleanup path rather than firing stop() from inside a catch
            // block on an object whose invariants may already be broken.
            RunGuarded(uuid, className, nameof(stop), () => instance.stop(), bypassFaultGate: true);
        }
    }

    [UnmanagedCallersOnly]
    public static void fixedUpdate(int handle, float dt) => RunFixedUpdate(handle, dt);

    internal static void RunFixedUpdate(string uuid, string className, float dt) =>
        RunFixedUpdate(TickHandles.Of(Key(uuid, className)), dt);

    internal static void RunFixedUpdate(int handle, float dt)
    {
        if (TickHandles.TryGet(handle, out var entry))
        {
            RunKeyed(entry.Key, entry.Uuid, entry.ClassName, nameof(fixedUpdate), () =>
            {
                // A dropped timer callback leaves the other timers and fixedUpdate to run.
                entry.Instance.tickTimers(dt, ex => _continuation.TryContinue(entry.Instance, entry.Uuid,
                                                                              entry.ClassName, "a timer callback",
                                                                              "a timer callback", ex));
                entry.Instance.fixedUpdate(dt);
            }, bypassFaultGate: false);
        }
    }

    [UnmanagedCallersOnly]
    public static void variableUpdate(int handle)
    {
        if (TickHandles.TryGet(handle, out var entry))
        {
            RunKeyed(entry.Key, entry.Uuid, entry.ClassName, nameof(variableUpdate),
                     () => entry.Instance.variableUpdate(), bypassFaultGate: false);
        }
    }

    // eventType matches CollisionEvent in ScriptSystem.h: 0 = enter, 1 = stay, 2 = exit, 3 to 5 the trigger ones.
    // contact points at a CollisionContactData, or is zero when there is none.
    [UnmanagedCallersOnly]
    public static unsafe void onCollision(IntPtr uuidPtr, IntPtr classNamePtr, IntPtr otherUuidPtr, int eventType,
                                   IntPtr contact)
    {
        var other = Marshal.PtrToStringUTF8(otherUuidPtr)!;
        DeliverCollision(Marshal.PtrToStringUTF8(uuidPtr)!, Marshal.PtrToStringUTF8(classNamePtr)!, other, eventType,
                         contact == IntPtr.Zero ? null : ((CollisionContactData*)contact)->toCollision(other));
    }

    // Collision callbacks exist only on ScriptBase; a scene script under the key ignores the event.
    internal static void DeliverCollision(string uuid, string className, string other, int eventType,
                                          Collision? collision = null)
    {
        if (!_instances.TryGetValue(Key(uuid, className), out var found) || found is not ScriptBase instance)
        {
            return;
        }

        RunGuarded(uuid, className, nameof(onCollision), () =>
        {
            DeliverSolidContact(instance, other, eventType, collision);
            DeliverTriggerContact(instance, other, eventType);
        });
    }

    private static void DeliverSolidContact(ScriptBase instance, string other, int eventType, Collision? collision)
    {
        switch (eventType)
        {
            case 0: instance.onCollisionEnter(collision ?? new Collision(other)); break;
            case 1: instance.onCollisionStay(collision ?? new Collision(other)); break;
            case 2: instance.onCollisionExit(other); break;
        }
    }

    private static void DeliverTriggerContact(ScriptBase instance, string other, int eventType)
    {
        switch (eventType)
        {
            case 3: instance.onTriggerEnter(other); break;
            case 4: instance.onTriggerStay(other); break;
            case 5: instance.onTriggerExit(other); break;
        }
    }

    [UnmanagedCallersOnly]
    public static void onAnimationFinished(IntPtr uuidPtr, IntPtr classNamePtr, IntPtr clipNamePtr)
    {
        DeliverAnimationFinished(Marshal.PtrToStringUTF8(uuidPtr)!, Marshal.PtrToStringUTF8(classNamePtr)!,
                                 Marshal.PtrToStringUTF8(clipNamePtr)!);
    }

    // Like collisions, only a ScriptBase has this callback.
    internal static void DeliverAnimationFinished(string uuid, string className, string clipName)
    {
        if (!_instances.TryGetValue(Key(uuid, className), out var found) || found is not ScriptBase instance)
        {
            return;
        }

        RunGuarded(uuid, className, nameof(onAnimationFinished), () => instance.onAnimationFinished(clipName));
    }

    // eventType matches SceneEvent in ScriptSystem.h: 0 = loaded, 1 = unloading, 2 = objectSpawned,
    // 3 = objectDestroyed, 4 = playerJoined, 5 = playerLeft.
    [UnmanagedCallersOnly]
    public static void onSceneEvent(IntPtr uuidPtr, IntPtr classNamePtr, int eventType, IntPtr objectUuidPtr,
                                    int slot)
    {
        DeliverSceneEvent(Marshal.PtrToStringUTF8(uuidPtr)!, Marshal.PtrToStringUTF8(classNamePtr)!, eventType,
                          Marshal.PtrToStringUTF8(objectUuidPtr)!, slot);
    }

    // Scene events exist only on SceneScript; an object script under the key ignores them, as does an
    // unknown event code.
    internal static void DeliverSceneEvent(string uuid, string className, int eventType, string objectUuid,
                                           int slot)
    {
        if (!_instances.TryGetValue(Key(uuid, className), out var found) || found is not SceneScript instance)
        {
            return;
        }

        RunGuarded(uuid, className, "onSceneEvent", () =>
        {
            switch (eventType)
            {
                case 0: instance.onSceneLoaded(); break;
                case 1: instance.onSceneUnloading(); break;
                case 2: instance.onObjectSpawned(objectUuid); break;
                case 3: instance.onObjectDestroyed(objectUuid); break;
                case 4: instance.onPlayerJoined(slot); break;
                case 5: instance.onPlayerLeft(slot); break;
            }
        });
    }
}

internal sealed class ScriptContext : AssemblyLoadContext
{
    public Type[] ScriptTypes { get; }

    public Type? FindType(string name) => ScriptTypes.FirstOrDefault(t => t.Name == name);

    protected override Assembly? Load(AssemblyName name)
    {
        if (name.Name == typeof(ScriptBase).Assembly.GetName().Name)
        {
            return typeof(ScriptBase).Assembly;
        }

        return null;
    }

    // Loading the symbols puts the file and line of each frame in an exception's stack trace.
    public ScriptContext(Stream dll, Stream symbols) : base(isCollectible: true)
    {
        var asm = LoadFromStream(dll, symbols);

        ScriptTypes = asm.GetTypes()
            .Where(t => t.IsSubclassOf(typeof(ScriptInstance)) && !t.IsAbstract && t.IsPublic)
            .ToArray();
    }
}
