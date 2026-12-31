using System;
using System.Collections.Generic;
using System.IO;
using System.Linq;
using System.Text.Json.Nodes;
using System.Threading.Tasks;
using Avalonia;
using Avalonia.Controls;
using Avalonia.Markup.Xaml.Styling;
using Avalonia.Media;
using Avalonia.Themes.Fluent;
using ECS3DLauncher.Services;
using ECS3DLauncher.Shell;

namespace ECS3DManagedTests;

internal sealed class NoNetwork : INetworkInfo
{
  public IReadOnlyList<NetworkInterfaceInfo> GetInterfaces() => [];
}

// A main window view model over fakes: every effect that would leave the process lands in the recording runner or
// in the lists below.
internal sealed class SmokeRig
{
  public SmokeRig(SmokeScenario scenario)
  {
    Launcher.AddEngine(LauncherRig.LauncherDir, scenario.MissingExecutables ?? []);
    scenario.Arrange?.Invoke(this);
    Main = NewMain(NewHosting(scenario.Network ?? new NoNetwork()));
    WireOsCalls(Main);
  }

  public LauncherRig Launcher { get; } = new();

  public RecordingProcessRunner Runner { get; } = new();

  public ProjectTreeFileSystem Tree { get; } = new();

  public List<string> ShownFolders { get; } = [];

  public List<string> OpenedUrls { get; } = [];

  public MainWindowViewModel Main { get; }

  public object[] CommandOwners =>
    new object?[]
    {
      Main, Main.Projects, Main.Library, Main.Library.Samples, Main.Library.Templates, Main.Learn, Main.Settings,
      Main.Updates, Main.Hosting, Main.Hosting.Panel, Main.Prompt, Main.JoinDialog, Main.NewProject,
    }.OfType<object>().ToArray();

  private static HostingServices NewHosting(INetworkInfo network)
  {
    var probe = new FakePortProbe();
    var clock = new FakeClock();
    return new HostingServices(
      network,
      launcher => new HostSession(
        launcher,
        probe,
        ShellFixtures.UserData,
        clock,
        TimeSpan.FromSeconds(10),
        TimeSpan.FromMilliseconds(200),
        (span, _) =>
        {
          clock.Advance(span);
          probe.Accepts = true;
          return Task.CompletedTask;
        }));
  }

  private MainWindowViewModel NewMain(HostingServices services) =>
    new(
      Launcher.NewEditor(),
      Launcher.NewRecents(),
      Runner,
      new EarlyExitWatcher(ShellFixtures.UserData, TimeSpan.FromHours(1)),
      Launcher.NewCatalog(),
      _ => null,
      "1.2.3",
      action => action(),
      () => Launcher.Time.Now,
      Tree,
      action => action(),
      new ProjectCreator(Tree, Launcher.Log),
      services)
    {
      ToastDelay = ToastDelays.Never,
      NewProjectCheckDelay = _ => Task.CompletedTask,
    };

  private void WireOsCalls(MainWindowViewModel main)
  {
    main.ShowFolder = folder =>
    {
      ShownFolders.Add(folder);
      return Task.FromResult(true);
    };
    main.OpenUrl = url =>
    {
      OpenedUrls.Add(url);
      return Task.FromResult(true);
    };
    main.OpenLogFile = _ => Task.FromResult(true);
    main.PickProjectFolder = () => Task.FromResult<string?>(null);
    main.PickProjectFile = () => Task.FromResult<string?>(null);
    main.PickProjectsFolder = () => Task.FromResult<string?>(null);
  }
}

internal sealed record SmokeScenario(
  string Name,
  string Nav,
  Action<SmokeRig>? Arrange = null,
  Action<MainWindowViewModel>? Adjust = null,
  EngineExecutable[]? MissingExecutables = null,
  INetworkInfo? Network = null);

internal static class SmokeScenarios
{
  public const string Alpha = "/work/alpha";
  public const string Beta = "/work/beta";
  public const string Gamma = "/games/gamma";

  public static readonly SmokeScenario FirstRun = new("projects first run", "projects");

  public static readonly SmokeScenario ProjectsGrid = new("projects grid", "projects", SeedProjects);

  public static readonly SmokeScenario ProjectsList = new(
    "projects list", "projects", SeedProjects, main => main.Projects.IsGridView = false);

  public static readonly SmokeScenario Catalog = new("library with catalog", "library", SeedCatalog);

  public static readonly SmokeScenario EmptyCatalog = new("library with no catalog", "library");

  public static readonly SmokeScenario Guides = new("learn", "learn");

  public static readonly SmokeScenario Preferences = new("settings", "settings");

  // Alpha and gamma are on disk, gamma is pinned, and beta has a folder with no project file, so it is missing.
  private static void SeedProjects(SmokeRig rig)
  {
    rig.Tree.AddProject(Alpha);
    rig.Tree.AddProject(Gamma);
    rig.Tree.AddFolder(Beta);
    var entries = new[] { (Alpha, false), (Beta, false), (Gamma, true) };
    var projects = entries.Select((entry, index) => new JsonObject
    {
      ["path"] = entry.Item1,
      ["name"] = entry.Item1[(entry.Item1.LastIndexOf('/') + 1)..],
      ["lastOpenedUtc"] = $"2026-10-18T1{index}:00:00Z",
      ["pinned"] = entry.Item2,
    });
    var document = new JsonObject
    {
      ["version"] = 1,
      ["projects"] = new JsonArray(projects.Cast<JsonNode?>().ToArray()),
    };
    rig.Launcher.Files.Seed(rig.Launcher.RecentsPath, document.ToJsonString());
  }

  private static void AddEntry(SmokeRig rig, string id, string name, string category, string extra = "")
  {
    var templates = Path.Combine(Path.GetFullPath(LauncherRig.LauncherDir), "templates");
    var folder = Path.Combine(templates, id);
    rig.Launcher.Files.AddDirectory(templates);
    rig.Launcher.Files.AddDirectory(folder);
    rig.Launcher.Files.Seed(
      Path.Combine(folder, "template.json"),
      "{\"id\":\"" + id + "\",\"name\":\"" + name + "\",\"description\":\"About " + name + "\",\"category\":\""
      + category + "\",\"tags\":[\"tag\"],\"thumbnail\":\"thumbnail.png\",\"entryScene\":\"Main\","
      + "\"minEngineVersion\":\"0.0.1\"" + extra + "}");
  }

  private static void SeedCatalog(SmokeRig rig)
  {
    AddEntry(rig, "arena", "Arena", "template");
    AddEntry(rig, "blank", "Blank", "template");
    AddEntry(rig, "rush", "Coin Rush", "sample", ",\"players\":{\"min\":1,\"max\":4}");
    AddEntry(rig, "playground", "Physics Playground", "sample");
  }
}

// The theme names its fonts under the launcher's own assembly, which this one is not, and a headless window never
// finishes measuring text it cannot resolve, so both keys are replaced with the platform default.
// The theme goes on the application for the length of a test and comes off again, so the themeless tests that
// share the process see none of it. Application resources are replaced rather than added to, because a stub
// another test left there would otherwise shadow the real key.
internal sealed class LauncherTheme : IDisposable
{
  private readonly Application _app = Application.Current!;
  private readonly IResourceDictionary _saved;
  private readonly FluentTheme _fluent = new();
  private StyleInclude? _appStyles;

  public LauncherTheme()
  {
    _saved = _app.Resources;
    try
    {
      Install();
    }
    catch (Exception)
    {
      Dispose();
      throw;
    }
  }

  public void Dispose()
  {
    if (_appStyles is not null)
    {
      _app.Styles.Remove(_appStyles);
    }

    _app.Styles.Remove(_fluent);
    _app.Resources = _saved;
  }

  private static ResourceInclude Resource(Uri baseUri, string path) =>
    new(baseUri) { Source = new Uri(path, UriKind.Relative) };

  private void Install()
  {
    var baseUri = new Uri("avares://ECS3DManagedTests/");
    var resources = new ResourceDictionary();
    resources.MergedDictionaries.Add(Resource(baseUri, "/Launcher/Shared/Resources/Theme.axaml"));
    resources.MergedDictionaries.Add(Resource(baseUri, "/Launcher/Shared/Resources/Icons.axaml"));
    resources["ContentFontFamily"] = FontFamily.Default;
    resources["MonoFontFamily"] = FontFamily.Default;
    _app.Resources = resources;
    _app.Styles.Add(_fluent);
    _appStyles = new StyleInclude(baseUri)
    {
      Source = new Uri("/Launcher/Shared/Styles/AppStyles.axaml", UriKind.Relative),
    };
    _app.Styles.Add(_appStyles);
  }
}
