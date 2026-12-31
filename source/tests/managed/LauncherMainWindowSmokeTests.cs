using System;
using System.Collections.Generic;
using System.IO;
using System.Linq;
using System.Net;
using System.Threading.Tasks;
using Avalonia.Automation;
using Avalonia.Controls;
using Avalonia.Input.Platform;
using Avalonia.Threading;
using Avalonia.VisualTree;
using ECS3DLauncher.Services;
using ECS3DLauncher.Shell;
using ECS3DLauncher.Tabs.Library;
using ECS3DLauncher.Tabs.Projects;
using ECS3DLauncher.Tabs.Settings;
using ECS3DLauncher.Tabs.Templates;
using Xunit;
using static ECS3DManagedTests.SmokeScenarios;

namespace ECS3DManagedTests;

// The sweeps of LauncherViewSmokeTests over the real main window: one for each state that puts different controls
// within reach, then what the shell's own controls do.
[Collection("AvaloniaHeadless")]
public class LauncherMainWindowSmokeTests
{
  private const string LogPath = "/logs/server.log";

  private sealed class OneWifi : INetworkInfo
  {
    public IReadOnlyList<NetworkInterfaceInfo> GetInterfaces() =>
      [new("wlan0", NetworkInterfaceKind.Wireless, true, true, [new IPAddress(new byte[] { 192, 168, 1, 24 })])];
  }

  private static readonly SmokeScenario NoEngine = new(
    "window with no engine", "projects", MissingExecutables: Enum.GetValues<EngineExecutable>());

  private static readonly SmokeScenario Toast = new(
    "window with a toast", "projects",
    Adjust: main => main.ShowNotice(new LaunchNotice("The editor closed early.", LogPath)));

  private static readonly SmokeScenario Hosting = new(
    "window with the hosting panel", "projects",
    Adjust: main => main.Hosting.Host(Alpha, "alpha"), Network: new OneWifi());

  private static readonly SmokeScenario HiddenPanel = Hosting with
  {
    Name = "window hosting with the panel hidden",
    Adjust = main =>
    {
      main.Hosting.Host(Alpha, "alpha");
      main.Hosting.HidePanel();
    },
  };

  private static readonly SmokeScenario QuitPrompt = Hosting with
  {
    Name = "window asking to stop hosting",
    Adjust = main =>
    {
      main.Hosting.Host(Alpha, "alpha");
      main.RequestClose();
    },
  };

  private static readonly SmokeScenario Join = new(
    "window with the join dialog", "projects",
    Adjust: main =>
    {
      main.OpenJoinCommand.Execute(null);
      main.JoinDialog!.Address = "192.168.1.24";
    });

  // The dialog only offers Create once the drive of the default location is there.
  private static readonly SmokeScenario Creating = new(
    "window with the new project dialog", "projects",
    rig =>
    {
      Catalog.Arrange!(rig);
      rig.Tree.AddFolder(Path.GetPathRoot(LauncherRig.DefaultProjects)!);
    },
    main =>
    {
      main.NewProjectCommand.Execute(null);
      main.NewProject!.ProjectName = "Smoke";
    });

  private static Task OnUi(Action action) => LauncherViewSmokeTests.OnUi(action);

  // The state is checked first, so a setup that does nothing cannot pass on the controls that are always there.
  private static void SweepWindow(
    SmokeScenario scenario, Func<MainWindowViewModel, bool> isUp, int buttons, int menus = 0, int menuItems = 0)
  {
    using (var subject = SmokeSubject.ShowMain(scenario))
    {
      Assert.True(isUp(subject.Rig!.Main), scenario.Name + ": the state is not up");
    }

    LauncherViewSmokeTests.AssertSweep(
      scenario.Name, () => SmokeSubject.ShowMain(scenario), buttons, menus, menuItems);
  }

  private static Control Named(SmokeSubject subject, string name) =>
    SmokeSweep.Pressables(subject.View).Single(control =>
      SmokeSweep.Describe(control, subject.Rig!.CommandOwners).Contains($"'{name}'"));

  private static void Press(SmokeSubject subject, string name)
  {
    SmokeSweep.Press(Named(subject, name));
    Dispatcher.UIThread.RunJobs();
  }

  private static bool Shows<T>(SmokeSubject subject)
    where T : Control =>
    subject.View.GetVisualDescendants().OfType<T>().Any(control => control.IsEffectivelyVisible);

  private static Window WindowOf(SmokeSubject subject) => (Window)subject.View;

  private static string? ClipboardText(SmokeSubject subject) =>
    WindowOf(subject).Clipboard!.TryGetTextAsync().GetAwaiter().GetResult();

  // Sidebar, header, caption and cards; the menus are the three cards'.
  [Fact]
  public Task TheWindowWithProjectsPressesEveryControl() => OnUi(() =>
    SweepWindow(ProjectsGrid, main => main.Projects.Projects.Count == 3, 20, 3, 14));

  [Fact]
  public Task TheWindowWithNoEnginePressesEveryControl() => OnUi(() =>
    SweepWindow(NoEngine, main => main.HasEngineBanner && main.ShowBannerSettingsButton, 12));

  [Fact]
  public Task TheWindowWithAToastPressesEveryControl() => OnUi(() =>
    SweepWindow(Toast, main => main.HasToast && main.HasToastLog, 15));

  [Fact]
  public Task TheHostingPanelPressesEveryControl() => OnUi(() =>
    SweepWindow(Hosting, main => main.Hosting is { IsPanelOpen: true, Panel.HasAddresses: true }, 8));

  [Fact]
  public Task TheHostingPillPressesEveryControl() => OnUi(() =>
    SweepWindow(HiddenPanel, main => main.Hosting is { IsHosting: true, IsPanelOpen: false }, 14));

  [Fact]
  public Task TheQuitPromptPressesEveryControl() => OnUi(() =>
    SweepWindow(QuitPrompt, main => main.HasPrompt && main.Hosting.IsHosting, 10));

  [Fact]
  public Task TheJoinDialogPressesEveryControl() => OnUi(() =>
    SweepWindow(Join, main => main.JoinDialog?.JoinCommand.CanExecute(null) == true, 5));

  [Fact]
  public Task TheNewProjectDialogPressesEveryControl() => OnUi(() =>
    SweepWindow(Creating, main => main.NewProject is { CanCreate: true }, 7));

  [Fact]
  public Task MinimizeMinimizesTheWindow() => OnUi(() =>
  {
    using var subject = SmokeSubject.ShowMain(FirstRun);
    Assert.Equal(WindowState.Normal, WindowOf(subject).WindowState);

    Press(subject, "Minimize");

    Assert.Equal(WindowState.Minimized, WindowOf(subject).WindowState);
  });

  [Fact]
  public Task MaximizeMaximizesAndThenRestores() => OnUi(() =>
  {
    using var subject = SmokeSubject.ShowMain(FirstRun);
    Assert.Equal(WindowState.Normal, WindowOf(subject).WindowState);

    Press(subject, "Maximize");

    Assert.Equal(WindowState.Maximized, WindowOf(subject).WindowState);
    Press(subject, "Restore");
    Assert.Equal(WindowState.Normal, WindowOf(subject).WindowState);
    Named(subject, "Maximize");
  });

  [Fact]
  public Task CloseClosesTheWindow() => OnUi(() =>
  {
    using var subject = SmokeSubject.ShowMain(FirstRun);
    Assert.False(subject.IsClosed);

    Press(subject, "Close");

    Assert.True(subject.IsClosed);
  });

  [Fact]
  public Task CloseWhileHostingAsksAndTheAnswerStopsTheServerAndCloses() => OnUi(() =>
  {
    using var subject = SmokeSubject.ShowMain(Hosting);
    var main = subject.Rig!.Main;
    var server = Assert.Single(subject.Rig.Runner.Processes);
    Assert.False(main.HasPrompt);

    Press(subject, "Close");

    Assert.False(subject.IsClosed);
    Assert.True(main.HasPrompt);
    Assert.False(server.HasExited);

    Press(subject, "Stop server and quit");

    Assert.True(server.HasExited);
    Assert.True(subject.IsClosed);
  });

  [Fact]
  public Task ASidebarButtonSwitchesTheTabShown() => OnUi(() =>
  {
    using var subject = SmokeSubject.ShowMain(FirstRun);
    Assert.True(Shows<ProjectsView>(subject));
    Assert.False(Shows<LibraryView>(subject));

    Press(subject, "Library");

    Assert.Equal("library", subject.Rig!.Main.ActiveNav);
    Assert.True(Shows<LibraryView>(subject));
    Assert.False(Shows<ProjectsView>(subject));
  });

  [Fact]
  public Task OpenSettingsInTheBannerGoesToSettings() => OnUi(() =>
  {
    using var subject = SmokeSubject.ShowMain(NoEngine);
    Assert.False(Shows<SettingsView>(subject));

    Press(subject, "Open Settings");

    Assert.Equal("settings", subject.Rig!.Main.ActiveNav);
    Assert.True(Shows<SettingsView>(subject));
  });

  [Fact]
  public Task DismissClearsTheToast() => OnUi(() =>
  {
    using var subject = SmokeSubject.ShowMain(Toast);
    Assert.True(subject.Rig!.Main.HasToast);

    Press(subject, "Dismiss");

    Assert.False(subject.Rig.Main.HasToast);
  });

  [Fact]
  public Task CopyPutsTheAddressOnTheClipboard() => OnUi(() =>
  {
    using var subject = SmokeSubject.ShowMain(Hosting);
    WindowOf(subject).Clipboard!.ClearAsync().GetAwaiter().GetResult();
    Assert.Null(ClipboardText(subject));

    Press(subject, "Copy");

    Assert.Equal("192.168.1.24:3000", ClipboardText(subject));
  });

  [Fact]
  public Task HideClosesThePanelAndThePillReopensIt() => OnUi(() =>
  {
    using var subject = SmokeSubject.ShowMain(Hosting);
    var hosting = subject.Rig!.Main.Hosting;
    Assert.True(hosting.IsPanelOpen);

    Press(subject, "Hide");

    Assert.False(hosting.IsPanelOpen);
    Press(subject, "Show the hosting panel");
    Assert.True(hosting.IsPanelOpen);
  });

  [Fact]
  public Task StopServerEndsHosting() => OnUi(() =>
  {
    using var subject = SmokeSubject.ShowMain(Hosting);
    var server = Assert.Single(subject.Rig!.Runner.Processes);
    Assert.True(subject.Rig.Main.Hosting.IsHosting);

    Press(subject, "Stop server");

    Assert.False(subject.Rig.Main.Hosting.IsHosting);
    Assert.True(server.HasExited);
  });

  [Fact]
  public Task JoinAGameOpensTheJoinDialog() => OnUi(() =>
  {
    using var subject = SmokeSubject.ShowMain(FirstRun);
    Assert.False(Shows<JoinDialog>(subject));

    Press(subject, "Join a game");

    Assert.NotNull(subject.Rig!.Main.JoinDialog);
    Assert.True(Shows<JoinDialog>(subject));
  });

  [Fact]
  public Task NewProjectOpensItsDialog() => OnUi(() =>
  {
    using var subject = SmokeSubject.ShowMain(new SmokeScenario("window with templates", "projects", Catalog.Arrange));
    Assert.False(Shows<NewProjectDialog>(subject));

    // The first-run cards offer one as well; this is the header's.
    var header = SmokeSweep.Pressables(subject.View).Single(control =>
      control is Button button && button.Command == subject.Rig!.Main.NewProjectCommand);
    SmokeSweep.Press(header);
    Dispatcher.UIThread.RunJobs();

    Assert.NotNull(subject.Rig!.Main.NewProject);
    Assert.True(Shows<NewProjectDialog>(subject));
  });

  // The rig's tree cannot create folders, so the attempt fails; its warning must not go to the user's own log file.
  [Fact]
  public Task CreateProjectReportsToTheRigsLog() => OnUi(() =>
  {
    using var subject = SmokeSubject.ShowMain(Creating);
    var warnings = subject.Rig!.Launcher.Log.Warnings;
    Assert.DoesNotContain(warnings, warning => warning.Contains("Smoke"));

    Press(subject, "Create project");

    Assert.Contains(warnings, warning => warning.Contains("Creating project") && warning.Contains("Smoke"));
  });

  [Fact]
  public Task TheSweepBlamesOnlyTheWindowButtonThatThrows() => OnUi(() =>
  {
    void ThrowOnMaximize(MainWindow window) =>
      window.FindControl<Button>("MaxButton")!.Click += (_, _) => throw new InvalidOperationException("window canary");

    var result = SmokeSweep.Sweep("canary", () => SmokeSubject.ShowMain(FirstRun, ThrowOnMaximize));

    var failure = Assert.Single(result.Failures);
    Assert.Contains("'Maximize'", failure);
    Assert.Contains("window canary", failure);
  });
}
