using System;
using System.Linq;
using System.Threading.Tasks;
using Avalonia.Controls;
using Avalonia.VisualTree;
using ECS3DLauncher.Shell;
using Xunit;
using static ECS3DManagedTests.SmokeScenarios;

namespace ECS3DManagedTests;

// The Settings UPDATES section is part of the Settings tab sweep in LauncherViewSmokeTests; these tests assert what
// it and the shell's update banner show.
[Collection("AvaloniaHeadless")]
public class LauncherUpdateViewSmokeTests
{
  private static Task OnUi(Action action) => LauncherViewSmokeTests.OnUi(action);

  // Checked once before it is shown, so the banner has an offer; a running editor makes pressing Update stop at the
  // running-app check instead of installing.
  private static UpdateViewModel OfferedModel(UpdateFlow flow, LauncherRig launcher)
  {
    var offer = flow.Offer();
    flow.Running = [flow.RunningEntry("ECS3DEditor")];
    var editor = launcher.NewEditor();
    var model = new UpdateViewModel(
      flow.Coordinator(feed: flow.Feed(offer), editor: editor), editor, _ => { }, action => action(), _ => { }, (_, _) => { }, () => null);
    Check(model);
    return model;
  }

  private static void Check(UpdateViewModel model) => model.CheckNowAsync().GetAwaiter().GetResult();

  private static SmokeSubject ShowBanner(UpdateFlow flow, LauncherRig launcher) =>
    SmokeSubject.Wrap(new UpdateBanner { DataContext = OfferedModel(flow, launcher) });

  private static string[] Labels(SmokeSubject subject) =>
    SmokeSweep.Pressables(subject.View).Select(control => SmokeSweep.Describe(control, [])).ToArray();

  [Fact]
  public Task TheBannerPressesEveryControl() => OnUi(() =>
  {
    using var flow = new UpdateFlow();
    var launcher = new LauncherRig();

    var result = SmokeSweep.Sweep("update banner", () => ShowBanner(flow, launcher));

    Assert.True(result.Failures.Count == 0, string.Join(Environment.NewLine, result.Failures));
    Assert.Equal(3, result.Buttons);
  });

  [Fact]
  public Task TheBannerOffersUpdateLaterAndSkipAndShowsTheOffer() => OnUi(() =>
  {
    using var flow = new UpdateFlow();
    using var subject = ShowBanner(flow, new LauncherRig());

    var labels = Labels(subject);

    Assert.Contains(labels, label => label.Contains("'Update'"));
    Assert.Contains(labels, label => label.Contains("'Later'"));
    Assert.Contains(labels, label => label.Contains("'Skip this version'"));
    Assert.Contains(
      subject.View.GetVisualDescendants().OfType<TextBlock>(),
      text => text.Text == "ECS3D nightly 2026-12-19 #26 is available. You have nightly 2026-12-18 #5.");
  });

  [Fact]
  public Task TheBannerIsEmptyWithoutAnOffer() => OnUi(() =>
  {
    using var flow = new UpdateFlow();
    var launcher = new LauncherRig();
    var model = OfferedModel(flow, launcher);
    model.LaterCommand.Execute(null);
    using var subject = SmokeSubject.Wrap(new UpdateBanner { DataContext = model });

    Assert.Empty(Labels(subject));
  });

  [Fact]
  public Task TheBannerShowsTryAgainOnceTheUpdateIsBlocked() => OnUi(() =>
  {
    using var flow = new UpdateFlow();
    var model = OfferedModel(flow, new LauncherRig());
    using var subject = SmokeSubject.Wrap(new UpdateBanner { DataContext = model });
    Assert.DoesNotContain(Labels(subject), label => label.Contains("'Try again'"));

    SmokeSweep.Press(SmokeSweep.Pressables(subject.View).Single(control => SmokeSweep.Describe(control, []).Contains("'Update'")));
    Avalonia.Threading.Dispatcher.UIThread.RunJobs();
    Eventually(() => model.IsBlocked);
    Avalonia.Threading.Dispatcher.UIThread.RunJobs();

    Assert.Contains(Labels(subject), label => label.Contains("'Try again'"));
    Assert.Contains(
      subject.View.GetVisualDescendants().OfType<TextBlock>(),
      text => text.Text == "Close 1 editor to update.");
  });

  [Fact]
  public Task ABrokenBannerFailsTheSweep() => OnUi(() =>
  {
    using var flow = new UpdateFlow();
    var launcher = new LauncherRig();

    var result = SmokeSweep.Sweep("broken banner", () =>
    {
      var model = OfferedModel(flow, launcher);
      model.PropertyChanged += (_, args) =>
      {
        if (args.PropertyName == nameof(UpdateViewModel.HasBanner))
        {
          throw new InvalidOperationException("banner canary");
        }
      };
      return SmokeSubject.Wrap(new UpdateBanner { DataContext = model });
    });

    Assert.Contains(result.Failures, failure => failure.Contains("banner canary") && failure.Contains("'Later'"));
    Assert.Contains(result.Failures, failure => failure.Contains("banner canary") && failure.Contains("'Skip this version'"));
    Assert.Equal(3, result.Buttons);
  });

  [Fact]
  public Task AFailedRestartLeavesTheBannerWithTheRestartTextAndNoButtons() => OnUi(() =>
  {
    using var flow = new UpdateFlow();
    var launcher = new LauncherRig();
    var editor = launcher.NewEditor();
    var coordinator = flow.Coordinator(
      feed: flow.Feed(flow.Offer()), editor: editor, relaunch: _ => throw new InvalidOperationException("no launcher"));
    var model = new UpdateViewModel(coordinator, editor, _ => { }, action => action(), _ => { }, (_, _) => { }, () => null);
    Check(model);
    using var subject = SmokeSubject.Wrap(new UpdateBanner { DataContext = model });
    Assert.NotEmpty(Labels(subject));

    SmokeSweep.Press(SmokeSweep.Pressables(subject.View).Single(control => SmokeSweep.Describe(control, []).Contains("'Update'")));
    Eventually(() => model.IsRestartNeeded);
    Avalonia.Threading.Dispatcher.UIThread.RunJobs();

    Assert.True(model.IsRestartNeeded);
    Assert.Empty(Labels(subject));
    Assert.Contains(
      subject.View.GetVisualDescendants().OfType<TextBlock>(),
      text => text.Text == "Close and reopen the launcher to finish updating.");
  });
  private static void Eventually(Func<bool> condition)
  {
    for (var i = 0; i < 300 && !condition(); i++)
    {
      System.Threading.Thread.Sleep(10);
      Avalonia.Threading.Dispatcher.UIThread.RunJobs();
    }
  }

  [Fact]
  public Task TheSettingsTabShowsTheUpdatesSection() => OnUi(() =>
  {
    using var subject = SmokeSubject.Show(Preferences);

    var texts = subject.View.GetVisualDescendants().OfType<TextBlock>().Select(text => text.Text).ToArray();
    var box = Assert.Single(subject.View.GetVisualDescendants().OfType<ComboBox>());

    Assert.Contains("UPDATES", texts);
    Assert.Contains("Updates are available only in a downloaded package; this is a development build.", texts);
    Assert.Contains("Development build", texts);
    Assert.Equal(2, box.ItemCount);
    box.IsDropDownOpen = true;
    Avalonia.Threading.Dispatcher.UIThread.RunJobs();
    var nightly = Assert.IsType<ComboBoxItem>(box.ContainerFromIndex(0));
    var stable = Assert.IsType<ComboBoxItem>(box.ContainerFromIndex(1));
    Assert.True(nightly.IsEnabled);
    Assert.False(stable.IsEnabled);
    box.IsDropDownOpen = false;
    Assert.Contains(SmokeSweep.Pressables(subject.View), control => SmokeSweep.Describe(control, []).Contains("'Check now'"));
    Assert.DoesNotContain(SmokeSweep.Pressables(subject.View), control => SmokeSweep.Describe(control, []).Contains("Roll back"));
  });

  [Fact]
  public Task CheckNowInTheSettingsTabRunsTheCheck() => OnUi(() =>
  {
    using var subject = SmokeSubject.Show(Preferences);
    var updates = subject.Rig!.Main.Updates;
    var check = SmokeSweep.Pressables(subject.View)
      .Single(control => SmokeSweep.Describe(control, subject.Rig.CommandOwners).Contains("CheckNowCommand"));

    SmokeSweep.Press(check);

    Assert.Equal("Updates are available only in a downloaded package; this is a development build.", updates.StatusText);
    Assert.True(updates.CheckNowCommand.CanExecute(null));
  });
}
