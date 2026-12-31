using System;
using System.IO;
using System.Linq;
using System.Threading.Tasks;
using Avalonia.Controls;
using Avalonia.VisualTree;
using ECS3DLauncher.Services;
using ECS3DLauncher.Shared.Models;
using Xunit;
using static ECS3DManagedTests.SmokeScenarios;

namespace ECS3DManagedTests;

// Builds each tab's real view over the real view model and presses every enabled control in it, so a handler that
// throws, or a command that is not bound, fails here without a test written for that one control. Pressing proves
// nothing about the effect, so the tests below the sweeps assert a few.
[Collection("AvaloniaHeadless")]
public class LauncherViewSmokeTests
{
  internal static Task OnUi(Action action) =>
    LauncherCardMenuTests.OnUiThread(() =>
    {
      using var theme = new LauncherTheme();
      action();
    });

  internal static void AssertSweep(
    string name, Func<SmokeSubject> show, int buttonsAtLeast, int menusAtLeast, int menuItemsAtLeast)
  {
    var result = SmokeSweep.Sweep(name, show);

    Assert.True(result.Failures.Count == 0, string.Join(Environment.NewLine, result.Failures));
    Assert.True(result.Buttons >= buttonsAtLeast, $"{name}: {result.Buttons} buttons, expected {buttonsAtLeast}");
    Assert.True(result.Menus >= menusAtLeast, $"{name}: {result.Menus} menus, expected {menusAtLeast}");
    Assert.True(
      result.MenuItems >= menuItemsAtLeast, $"{name}: {result.MenuItems} menu items, expected {menuItemsAtLeast}");
  }

  private static void AssertSweep(SmokeScenario scenario, int buttonsAtLeast, int menusAtLeast, int menuItemsAtLeast) =>
    AssertSweep(scenario.Name, () => SmokeSubject.Show(scenario), buttonsAtLeast, menusAtLeast, menuItemsAtLeast);

  private static Control FindPressable(SmokeSubject subject, string name, string subjectName) =>
    SmokeSweep.Pressables(subject.View).Single(control =>
    {
      var label = SmokeSweep.Describe(control, subject.Rig!.CommandOwners);
      return label.Contains($"'{name}'") && label.Contains($"on '{subjectName}'");
    });

  private static MenuItem FindMenuItem(SmokeSubject subject, string projectName, string header)
  {
    var owner = SmokeSweep.MenuOwners(subject.View)
      .Single(control => control.DataContext is Project project && project.Name == projectName);
    return SmokeSweep.OpenMenu(owner).Single(item => item.Header as string == header);
  }

  private static string FileOf(EngineExecutable executable) =>
    EngineExecutableNames.FileName(executable, HostOs.Linux);

  [Fact]
  public Task ProjectsFirstRunPressesEveryControl() => OnUi(() => AssertSweep(FirstRun, 3, 0, 0));

  [Fact]
  public Task ProjectsGridPressesEveryControl() => OnUi(() => AssertSweep(ProjectsGrid, 8, 3, 14));

  [Fact]
  public Task ProjectsListPressesEveryControl() => OnUi(() => AssertSweep(ProjectsList, 8, 3, 14));

  [Fact]
  public Task LibraryWithACatalogPressesEveryControl() => OnUi(() => AssertSweep(Catalog, 8, 0, 0));

  [Fact]
  public Task LibraryWithNoCatalogPressesEveryControl() => OnUi(() => AssertSweep(EmptyCatalog, 1, 0, 0));

  [Fact]
  public Task LearnPressesEveryControl() => OnUi(() => AssertSweep(Guides, 8, 0, 0));

  [Fact]
  public Task SettingsPressesEveryControl() => OnUi(() => AssertSweep(Preferences, 6, 0, 0));

  [Fact]
  public Task OpenOnAPresentProjectLaunchesTheEditorForIt() => OnUi(() =>
  {
    using var subject = SmokeSubject.Show(ProjectsGrid);

    SmokeSweep.Press(FindPressable(subject, "Open", "alpha"));

    var launch = Assert.Single(subject.Rig!.Runner.Launches);
    Assert.Equal(FileOf(EngineExecutable.Editor), Path.GetFileName(launch.FileName));
    Assert.Contains(Alpha, launch.Arguments);
  });

  [Fact]
  public Task TheMoreButtonOpensItsCardsMenu() => OnUi(() =>
  {
    using var subject = SmokeSubject.Show(ProjectsGrid);
    int OpenMenus() =>
      subject.View.GetVisualDescendants().OfType<Control>().Count(control => control.ContextMenu is { IsOpen: true });
    Assert.Equal(0, OpenMenus());

    SmokeSweep.Press(FindPressable(subject, "More actions", "gamma"));

    Assert.Equal(1, OpenMenus());
  });

  [Fact]
  public Task ALocateButtonIsOfferedForAMissingProjectAndOpenIsNot() => OnUi(() =>
  {
    using var subject = SmokeSubject.Show(ProjectsGrid);
    var owners = subject.Rig!.CommandOwners;
    var labels = SmokeSweep.Pressables(subject.View).Select(control => SmokeSweep.Describe(control, owners)).ToList();

    Assert.Contains(labels, label => label.Contains("'Locate'") && label.Contains("on 'beta'"));
    Assert.DoesNotContain(labels, label => label.Contains("'Open'") && label.Contains("on 'beta'"));
  });

  [Fact]
  public Task PinToTopInTheCardMenuPinsTheProject() => OnUi(() =>
  {
    using var subject = SmokeSubject.Show(ProjectsGrid);
    var projects = subject.Rig!.Main.Projects.Projects;
    Assert.False(projects.Single(project => project.Name == "alpha").Pinned);

    SmokeSweep.Press(FindMenuItem(subject, "alpha", "Pin to top"));

    Assert.True(projects.Single(project => project.Name == "alpha").Pinned);
  });

  [Fact]
  public Task RemoveFromListInTheCardMenuRemovesTheProject() => OnUi(() =>
  {
    using var subject = SmokeSubject.Show(ProjectsGrid);
    var projects = subject.Rig!.Main.Projects.Projects;
    Assert.Contains(projects, project => project.Name == "alpha");

    SmokeSweep.Press(FindMenuItem(subject, "alpha", "Remove from list"));

    Assert.DoesNotContain(projects, project => project.Name == "alpha");
    Assert.Equal(2, projects.Count);
  });

  [Fact]
  public Task ResetToDefaultClearsTheEngineFolder() => OnUi(() =>
  {
    var scenario = new SmokeScenario("settings", "settings", Adjust: main => main.Settings.EngineFolder = "/elsewhere");
    using var subject = SmokeSubject.Show(scenario);
    var settings = subject.Rig!.Main.Settings;
    Assert.Equal("/elsewhere", settings.EngineFolder);

    var reset = SmokeSweep.Pressables(subject.View)
      .Single(control => SmokeSweep.Describe(control, subject.Rig.CommandOwners).Contains("ResetEngineCommand"));
    SmokeSweep.Press(reset);

    Assert.Equal("", settings.EngineFolder);
  });

  [Fact]
  public Task AGuideCardOpensItsPage() => OnUi(() =>
  {
    using var subject = SmokeSubject.Show(Guides);
    var guide = subject.Rig!.Main.Learn.Guides[0];

    SmokeSweep.Press(FindPressable(subject, guide.Title, guide.Title));

    Assert.Single(subject.Rig.OpenedUrls);
  });

  [Fact]
  public Task HostOnAMultiplayerSampleStartsTheServer() => OnUi(() =>
  {
    using var subject = SmokeSubject.Show(Catalog);

    SmokeSweep.Press(FindPressable(subject, "Host", "Coin Rush"));

    Assert.Contains(
      subject.Rig!.Runner.Launches,
      launch => Path.GetFileName(launch.FileName) == FileOf(EngineExecutable.Server));
  });
}
