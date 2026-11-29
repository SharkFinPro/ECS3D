using System;
using System.Collections.Concurrent;
using System.Collections.Generic;
using System.IO;
using System.Linq;
using System.Reflection;
using System.Text.Json.Nodes;
using System.Threading.Tasks;
using System.Windows.Input;
using Avalonia;
using Avalonia.Automation;
using Avalonia.Automation.Peers;
using Avalonia.Automation.Provider;
using Avalonia.Controls;
using Avalonia.Controls.Primitives;
using Avalonia.Markup.Xaml.Styling;
using Avalonia.Media;
using Avalonia.Styling;
using Avalonia.Themes.Fluent;
using Avalonia.Threading;
using Avalonia.VisualTree;
using CommunityToolkit.Mvvm.Input;
using ECS3DLauncher.Services;
using ECS3DLauncher.Shared.Controls;
using ECS3DLauncher.Shared.Models;
using ECS3DLauncher.Shell;
using ECS3DLauncher.Tabs.Learn;
using ECS3DLauncher.Tabs.Library;
using ECS3DLauncher.Tabs.Projects;
using ECS3DLauncher.Tabs.Settings;
using Xunit;

namespace ECS3DManagedTests;

// Builds each tab's real view over the real view model and presses every enabled control in it, so a handler that
// throws fails here without a test written for that one control. The AvaloniaHeadless and FireAndForget
// collections both disable parallelization, so xUnit runs them one at a time and the global reporter is ours alone.
[Collection("AvaloniaHeadless")]
public class LauncherViewSmokeTests
{
  private const string Alpha = "/work/alpha";
  private const string Beta = "/work/beta";
  private const string Gamma = "/games/gamma";

  private sealed class NoNetwork : INetworkInfo
  {
    public IReadOnlyList<NetworkInterfaceInfo> GetInterfaces() => [];
  }

  // Every effect that would leave the process lands here or in the recording runner.
  private sealed class SmokeRig
  {
    public SmokeRig(Action<SmokeRig>? arrange)
    {
      Launcher.AddEngine(LauncherRig.LauncherDir);
      arrange?.Invoke(this);
      var probe = new FakePortProbe();
      var clock = new FakeClock();
      var services = new HostingServices(
        new NoNetwork(),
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
      Main = new MainWindowViewModel(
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
        services)
      {
        ToastDelay = ToastDelays.Never,
        NewProjectCheckDelay = _ => Task.CompletedTask,
        ShowFolder = folder =>
        {
          ShownFolders.Add(folder);
          return Task.FromResult(true);
        },
        OpenUrl = url =>
        {
          OpenedUrls.Add(url);
          return Task.FromResult(true);
        },
        OpenLogFile = _ => Task.FromResult(true),
        PickProjectFolder = () => Task.FromResult<string?>(null),
        PickProjectFile = () => Task.FromResult<string?>(null),
        PickProjectsFolder = () => Task.FromResult<string?>(null),
      };
    }

    public LauncherRig Launcher { get; } = new();

    public RecordingProcessRunner Runner { get; } = new();

    public ProjectTreeFileSystem Tree { get; } = new();

    public List<string> ShownFolders { get; } = [];

    public List<string> OpenedUrls { get; } = [];

    public MainWindowViewModel Main { get; }

    public object[] CommandOwners =>
      [Main, Main.Projects, Main.Library, Main.Library.Samples, Main.Library.Templates, Main.Learn, Main.Settings];
  }

  private sealed record Scenario(
    string Name,
    string Nav,
    Action<SmokeRig>? Arrange = null,
    Action<MainWindowViewModel>? Adjust = null);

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
    var document = new JsonObject { ["version"] = 1, ["projects"] = new JsonArray(projects.Cast<JsonNode?>().ToArray()) };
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

  private static readonly Scenario FirstRun = new("projects first run", "projects");

  private static readonly Scenario Grid = new("projects grid", "projects", SeedProjects);

  private static readonly Scenario List = new(
    "projects list", "projects", SeedProjects, main => main.Projects.IsGridView = false);

  private static readonly Scenario Catalog = new("library with catalog", "library", SeedCatalog);

  private static readonly Scenario EmptyCatalog = new("library with no catalog", "library");

  private static readonly Scenario Guides = new("learn", "learn");

  private static readonly Scenario Preferences = new("settings", "settings");

  // The theme names its fonts under the launcher's own assembly, which this one is not, and a headless window
  // never finishes measuring text it cannot resolve, so both keys are replaced with the platform default.
  // The theme goes on the application for the length of a test and comes off again, so the themeless tests that
  // share the process see none of it. Application resources are replaced rather than added to, because a stub
  // another test left there would otherwise shadow the real key.
  private sealed class LauncherTheme : IDisposable
  {
    private readonly Application _app = Application.Current!;
    private readonly IResourceDictionary _saved;
    private readonly FluentTheme _fluent = new();
    private readonly StyleInclude _appStyles;

    public LauncherTheme()
    {
      var baseUri = new Uri("avares://ECS3DManagedTests/");
      var resources = new ResourceDictionary();
      resources.MergedDictionaries.Add(
        new ResourceInclude(baseUri) { Source = new Uri("/Launcher/Shared/Resources/Theme.axaml", UriKind.Relative) });
      resources.MergedDictionaries.Add(
        new ResourceInclude(baseUri) { Source = new Uri("/Launcher/Shared/Resources/Icons.axaml", UriKind.Relative) });
      resources["ContentFontFamily"] = FontFamily.Default;
      resources["MonoFontFamily"] = FontFamily.Default;
      _saved = _app.Resources;
      _app.Resources = resources;
      _app.Styles.Add(_fluent);
      _appStyles = new StyleInclude(baseUri) { Source = new Uri("/Launcher/Shared/Styles/AppStyles.axaml", UriKind.Relative) };
      _app.Styles.Add(_appStyles);
    }

    public void Dispose()
    {
      _app.Styles.Remove(_appStyles);
      _app.Styles.Remove(_fluent);
      _app.Resources = _saved;
    }
  }

  private sealed class ErrorSink : IDisposable
  {
    private readonly ConcurrentQueue<Exception> _errors = new();

    public ErrorSink()
    {
      Dispatcher.UIThread.UnhandledException += OnUnhandled;
      FireAndForget.Install(_errors.Enqueue);
    }

    private void OnUnhandled(object? sender, DispatcherUnhandledExceptionEventArgs e)
    {
      _errors.Enqueue(e.Exception);
      e.Handled = true;
    }

    public List<Exception> Drain()
    {
      var drained = new List<Exception>();
      while (_errors.TryDequeue(out var error))
      {
        drained.Add(error);
      }

      return drained;
    }

    public void Dispose()
    {
      Dispatcher.UIThread.UnhandledException -= OnUnhandled;
      FireAndForget.Install(null);
    }
  }

  private sealed class Subject : IDisposable
  {
    private readonly Window _window;

    private Subject(Control view, Window window, SmokeRig? rig)
    {
      View = view;
      _window = window;
      Rig = rig;
    }

    public Control View { get; }

    public SmokeRig? Rig { get; }

    public static Subject Wrap(Control view, SmokeRig? rig = null)
    {
      var window = new Window { Width = 1200, Height = 2600, Content = view, RequestedThemeVariant = ThemeVariant.Dark };
      window.Show();
      Dispatcher.UIThread.RunJobs();
      window.UpdateLayout();
      return new Subject(view, window, rig);
    }

    public static Subject Show(Scenario scenario)
    {
      var rig = new SmokeRig(scenario.Arrange);
      rig.Main.ActiveNav = scenario.Nav;
      scenario.Adjust?.Invoke(rig.Main);
      var tab = rig.Main.CurrentTab!;
      Control view = tab switch
      {
        ProjectsViewModel => new ProjectsView(),
        LibraryViewModel => new LibraryView(),
        LearnViewModel => new LearnView(),
        SettingsViewModel => new SettingsView(),
        _ => throw new InvalidOperationException("No view for " + tab.GetType().Name),
      };
      view.DataContext = tab;
      return Wrap(view, rig);
    }

    public void Dispose()
    {
      foreach (var owner in MenuOwners(View))
      {
        owner.ContextMenu!.Close();
      }

      _window.Close();
      Dispatcher.UIThread.RunJobs();
    }
  }

  private static List<Control> Pressables(Control root) =>
    root.GetVisualDescendants()
      .OfType<Control>()
      .Where(control => control is Button or ToggleButton && control.TemplatedParent is null)
      .Where(control => control.IsEffectivelyVisible && control.IsEffectivelyEnabled)
      .ToList();

  private static List<Control> MenuOwners(Control root) =>
    root.GetVisualDescendants()
      .OfType<Control>()
      .Where(control => control.ContextMenu is not null && control.IsEffectivelyVisible)
      .ToList();

  private static List<MenuItem> OpenMenu(Control owner)
  {
    owner.ContextMenu!.Open(owner);
    Dispatcher.UIThread.RunJobs();
    return owner.ContextMenu.Items.OfType<MenuItem>().Where(item => item.IsVisible && item.IsEffectivelyEnabled).ToList();
  }

  private static void Press(Control control)
  {
    var peer = ControlAutomationPeer.CreatePeerForElement(control);
    if (peer.GetProvider<IInvokeProvider>() is { } invoke)
    {
      invoke.Invoke();
    }
    else if (peer.GetProvider<IToggleProvider>() is { } toggle)
    {
      toggle.Toggle();
    }
    else
    {
      throw new InvalidOperationException("Nothing can press " + control.GetType().Name);
    }
  }

  private static string? CommandName(ICommand? command, object[] owners)
  {
    if (command is null)
    {
      return null;
    }

    foreach (var owner in owners)
    {
      var property = owner.GetType()
        .GetProperties(BindingFlags.Public | BindingFlags.Instance)
        .FirstOrDefault(candidate => candidate.GetIndexParameters().Length == 0
          && ReferenceEquals(candidate.GetValue(owner), command));
      if (property is not null)
      {
        return property.Name;
      }
    }

    return null;
  }

  private static string Describe(Control control, object[] owners)
  {
    var name = AutomationProperties.GetName(control);
    if (string.IsNullOrEmpty(name))
    {
      name = control switch
      {
        MenuItem { Header: string header } => header,
        ContentControl { Content: string text } => text,
        _ => control.GetVisualDescendants().OfType<TextBlock>().FirstOrDefault()?.Text,
      };
    }

    var command = control switch
    {
      Button button => button.Command,
      MenuItem item => item.Command,
      _ => null,
    };
    var commandName = CommandName(command, owners);
    var subject = control.DataContext switch
    {
      Project project => project.Name,
      LibraryItem item => item.Name,
      LearnGuide guide => guide.Title,
      _ => null,
    };
    return $"{control.GetType().Name} '{name}'"
      + (commandName is null ? "" : $" (command {commandName})")
      + (subject is null ? "" : $" on '{subject}'");
  }

  private sealed record SweepResult(int Buttons, int Menus, int MenuItems, List<string> Failures);

  private static object[] OwnersOf(Subject subject) => subject.Rig?.CommandOwners ?? [];

  private static string MenuItemLabel(Control owner, MenuItem item, object[] owners) =>
    $"menu of {Describe(owner, owners)}: {Describe(item, owners)}";

  // Counts the targets in one fresh view, then presses each in a fresh view of its own, because a press changes
  // state: it opens a dialog, removes a card, regenerates the items.
  private static SweepResult Sweep(string name, Func<Subject> show)
  {
    using var errors = new ErrorSink();
    var failures = new List<string>();
    var buttonLabels = new List<string>();
    var menuItemLabels = new List<List<string>>();
    using (var probe = show())
    {
      var owners = OwnersOf(probe);
      buttonLabels.AddRange(Pressables(probe.View).Select(control => Describe(control, owners)));
      foreach (var owner in MenuOwners(probe.View))
      {
        menuItemLabels.Add(OpenMenu(owner).Select(item => MenuItemLabel(owner, item, owners)).ToList());
        owner.ContextMenu!.Close();
      }
    }

    void Attempt(string label, Func<Subject, (Control? Target, string Label)> find)
    {
      using var subject = show();
      try
      {
        var (target, found) = find(subject);
        if (target is null || found != label)
        {
          failures.Add($"[{name}] {label}: a fresh view has {(target is null ? "nothing" : "'" + found + "'")} there");
          return;
        }

        Press(target);
        Dispatcher.UIThread.RunJobs();
      }
      catch (Exception exception)
      {
        failures.Add($"[{name}] {label}: {exception}");
      }

      Dispatcher.UIThread.RunJobs();
      failures.AddRange(errors.Drain().Select(error => $"[{name}] {label}: {error}"));
    }

    for (var i = 0; i < buttonLabels.Count; i++)
    {
      var index = i;
      Attempt(
        buttonLabels[i],
        subject =>
        {
          var target = Pressables(subject.View).ElementAtOrDefault(index);
          return (target, target is null ? "" : Describe(target, OwnersOf(subject)));
        });
    }

    for (var m = 0; m < menuItemLabels.Count; m++)
    {
      for (var j = 0; j < menuItemLabels[m].Count; j++)
      {
        var (menu, item) = (m, j);
        Attempt(
          menuItemLabels[m][j],
          subject =>
          {
            var owner = MenuOwners(subject.View).ElementAtOrDefault(menu);
            var target = owner is null ? null : OpenMenu(owner).ElementAtOrDefault(item);
            return (target, target is null ? "" : MenuItemLabel(owner!, target, OwnersOf(subject)));
          });
      }
    }

    return new SweepResult(buttonLabels.Count, menuItemLabels.Count, menuItemLabels.Sum(items => items.Count), failures);
  }

  private static Task OnUi(Action action) =>
    LauncherCardMenuTests.OnUiThread(() =>
    {
      using var theme = new LauncherTheme();
      action();
    });

  private static void AssertSweep(Scenario scenario, int buttonsAtLeast, int menusAtLeast, int menuItemsAtLeast)
  {
    var result = Sweep(scenario.Name, () => Subject.Show(scenario));

    Assert.True(result.Failures.Count == 0, string.Join(Environment.NewLine, result.Failures));
    Assert.True(result.Buttons >= buttonsAtLeast, $"{scenario.Name}: {result.Buttons} buttons, expected {buttonsAtLeast}");
    Assert.True(result.Menus >= menusAtLeast, $"{scenario.Name}: {result.Menus} menus, expected {menusAtLeast}");
    Assert.True(
      result.MenuItems >= menuItemsAtLeast, $"{scenario.Name}: {result.MenuItems} menu items, expected {menuItemsAtLeast}");
  }

  [Fact]
  public Task ProjectsFirstRunPressesEveryControl() => OnUi(() => AssertSweep(FirstRun, 3, 0, 0));

  [Fact]
  public Task ProjectsGridPressesEveryControl() => OnUi(() => AssertSweep(Grid, 8, 3, 14));

  [Fact]
  public Task ProjectsListPressesEveryControl() => OnUi(() => AssertSweep(List, 8, 3, 14));

  [Fact]
  public Task LibraryWithACatalogPressesEveryControl() => OnUi(() => AssertSweep(Catalog, 8, 0, 0));

  [Fact]
  public Task LibraryWithNoCatalogPressesEveryControl() => OnUi(() => AssertSweep(EmptyCatalog, 1, 0, 0));

  [Fact]
  public Task LearnPressesEveryControl() => OnUi(() => AssertSweep(Guides, 8, 0, 0));

  [Fact]
  public Task SettingsPressesEveryControl() => OnUi(() => AssertSweep(Preferences, 6, 0, 0));

  private static Control FindPressable(Subject subject, string name, string subjectName) =>
    Pressables(subject.View).Single(control =>
    {
      var label = Describe(control, subject.Rig!.CommandOwners);
      return label.Contains($"'{name}'") && label.Contains($"on '{subjectName}'");
    });

  private static string FileOf(EngineExecutable executable) => EngineExecutableNames.FileName(executable, HostOs.Linux);

  [Fact]
  public Task OpenOnAPresentProjectLaunchesTheEditorForIt() => OnUi(() =>
  {
    using var subject = Subject.Show(Grid);

    Press(FindPressable(subject, "Open", "alpha"));

    var launch = Assert.Single(subject.Rig!.Runner.Launches);
    Assert.Equal(FileOf(EngineExecutable.Editor), Path.GetFileName(launch.FileName));
    Assert.Contains(Alpha, launch.Arguments);
  });

  [Fact]
  public Task TheMoreButtonOpensItsCardsMenu() => OnUi(() =>
  {
    using var subject = Subject.Show(Grid);
    var open = () => subject.View.GetVisualDescendants().OfType<Control>().Count(control => control.ContextMenu is { IsOpen: true });
    Assert.Equal(0, open());

    Press(FindPressable(subject, "More actions", "gamma"));

    Assert.Equal(1, open());
  });

  [Fact]
  public Task ALocateButtonIsOfferedForAMissingProjectAndOpenIsNot() => OnUi(() =>
  {
    using var subject = Subject.Show(Grid);
    var labels = Pressables(subject.View).Select(control => Describe(control, subject.Rig!.CommandOwners)).ToList();

    Assert.Contains(labels, label => label.Contains("'Locate'") && label.Contains("on 'beta'"));
    Assert.DoesNotContain(labels, label => label.Contains("'Open'") && label.Contains("on 'beta'"));
  });

  [Fact]
  public Task ResetToDefaultClearsTheEngineFolder() => OnUi(() =>
  {
    using var subject = Subject.Show(new Scenario("settings", "settings", null, main => main.Settings.EngineFolder = "/elsewhere"));
    var settings = subject.Rig!.Main.Settings;
    Assert.Equal("/elsewhere", settings.EngineFolder);

    Press(Pressables(subject.View).Single(control => Describe(control, subject.Rig.CommandOwners).Contains("ResetEngineCommand")));

    Assert.Equal("", settings.EngineFolder);
  });

  [Fact]
  public Task AGuideCardOpensItsPage() => OnUi(() =>
  {
    using var subject = Subject.Show(Guides);
    var guide = subject.Rig!.Main.Learn.Guides[0];

    Press(FindPressable(subject, guide.Title, guide.Title));

    Assert.Single(subject.Rig.OpenedUrls);
  });

  [Fact]
  public Task HostOnAMultiplayerSampleStartsTheServer() => OnUi(() =>
  {
    using var subject = Subject.Show(Catalog);

    Press(FindPressable(subject, "Host", "Coin Rush"));

    Assert.Contains(subject.Rig!.Runner.Launches, launch => Path.GetFileName(launch.FileName) == FileOf(EngineExecutable.Server));
  });

  private static Subject ShowCanary(Action<Button, Border> wire)
  {
    var button = new Button { Content = "Canary" };
    var owner = new Border { Child = button };
    wire(button, owner);
    return Subject.Wrap(new StackPanel { Children = { owner } });
  }

  [Fact]
  public Task TheSweepFindsAButtonWithNothingWrongOnce() => OnUi(() =>
  {
    var result = Sweep("canary", () => ShowCanary((_, _) => { }));

    Assert.Empty(result.Failures);
    Assert.Equal(1, result.Buttons);
  });

  [Fact]
  public Task TheSweepReportsAClickHandlerThatThrows() => OnUi(() =>
  {
    var result = Sweep(
      "canary", () => ShowCanary((button, _) => button.Click += (_, _) => throw new InvalidOperationException("click canary")));

    Assert.Contains(result.Failures, failure => failure.Contains("click canary") && failure.Contains("'Canary'"));
  });

  [Fact]
  public Task TheSweepReportsAMenuOpenedFromTheWrongControl() => OnUi(() =>
  {
    var result = Sweep(
      "canary",
      () => ShowCanary((button, owner) =>
      {
        owner.ContextMenu = new ContextMenu { Items = { new InvokableMenuItem { Header = "Entry" } } };
        button.Click += (sender, _) => owner.ContextMenu.Open((Control)sender!);
      }));

    Assert.Contains(result.Failures, failure => failure.Contains("ArgumentException") && failure.Contains("'Canary'"));
    Assert.Equal(1, result.Menus);
    Assert.Equal(1, result.MenuItems);
  });

  [Fact]
  public Task TheSweepReportsAnItemOfAMenuThatThrows() => OnUi(() =>
  {
    var result = Sweep(
      "canary",
      () => ShowCanary((_, owner) =>
      {
        var item = new InvokableMenuItem { Header = "Entry" };
        item.Click += (_, _) => throw new InvalidOperationException("item canary");
        owner.ContextMenu = new ContextMenu { Items = { item } };
      }));

    Assert.Contains(result.Failures, failure => failure.Contains("item canary") && failure.Contains("'Entry'"));
  });

  [Fact]
  public Task TheSweepReportsAnExceptionPostedToTheDispatcher() => OnUi(() =>
  {
    var result = Sweep(
      "canary",
      () => ShowCanary((button, _) =>
        button.Click += (_, _) => Dispatcher.UIThread.Post(() => throw new InvalidOperationException("post canary"))));

    Assert.Contains(result.Failures, failure => failure.Contains("post canary") && failure.Contains("'Canary'"));
  });

  [Fact]
  public Task TheSweepReportsAFaultedFireAndForgetCommand() => OnUi(() =>
  {
    var result = Sweep(
      "canary",
      () => ShowCanary((button, _) => button.Command =
        new RelayCommand(() => Task.FromException(new InvalidOperationException("task canary")).Forget())));

    Assert.Contains(result.Failures, failure => failure.Contains("task canary") && failure.Contains("'Canary'"));
  });
}
