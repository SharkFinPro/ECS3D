using System;
using System.Threading.Tasks;
using Avalonia.Controls;
using Avalonia.Threading;
using CommunityToolkit.Mvvm.Input;
using ECS3DLauncher.Services;
using ECS3DLauncher.Shared.Controls;
using Xunit;

namespace ECS3DManagedTests;

// Each test builds a small control that is broken in one way the smoke sweep must report, and runs the sweep itself
// over it.
[Collection("AvaloniaHeadless")]
public class LauncherViewSmokeCanaryTests
{
  private static Task OnUi(Action action) => LauncherViewSmokeTests.OnUi(action);

  // The button has a command that does nothing, so only the defect a test wires in is reported.
  private static SmokeSubject ShowCanary(Action<Button, Border> wire)
  {
    var button = new Button { Content = "Canary", Command = new RelayCommand(() => { }) };
    var owner = new Border { Child = button };
    wire(button, owner);
    return SmokeSubject.Wrap(new StackPanel { Children = { owner } });
  }

  private static SweepResult Sweep(Action<Button, Border> wire) =>
    SmokeSweep.Sweep("canary", () => ShowCanary(wire));

  private static bool Reports(SweepResult result, string text, string control) =>
    result.Failures.Exists(failure => failure.Contains(text) && failure.Contains(control));

  [Fact]
  public Task TheSweepFindsAButtonWithNothingWrongOnce() => OnUi(() =>
  {
    var result = Sweep((_, _) => { });

    Assert.Empty(result.Failures);
    Assert.Equal(1, result.Buttons);
  });

  [Fact]
  public Task TheSweepReportsAButtonWithNoCommandAndNoClickHandler() => OnUi(() =>
  {
    var result = Sweep((button, _) => button.Command = null);

    Assert.True(Reports(result, "no command", "'Canary'"), string.Join(Environment.NewLine, result.Failures));
  });

  [Fact]
  public Task TheSweepAllowsAMoreActionsButtonWithNoCommand() => OnUi(() =>
  {
    var result = Sweep((button, _) =>
    {
      button.Command = null;
      button.SetValue(Avalonia.Automation.AutomationProperties.NameProperty, "More actions");
    });

    Assert.Empty(result.Failures);
  });

  [Fact]
  public Task TheSweepReportsAClickHandlerThatThrows() => OnUi(() =>
  {
    var result = Sweep(
      (button, _) => button.Click += (_, _) => throw new InvalidOperationException("click canary"));

    Assert.True(Reports(result, "click canary", "'Canary'"));
  });

  [Fact]
  public Task TheSweepReportsAMenuOpenedFromTheWrongControl() => OnUi(() =>
  {
    var result = Sweep((button, owner) =>
    {
      owner.ContextMenu = new ContextMenu { Items = { new InvokableMenuItem { Header = "Entry" } } };
      button.Click += (sender, _) => owner.ContextMenu.Open((Control)sender!);
    });

    Assert.True(Reports(result, "ArgumentException", "'Canary'"));
    Assert.Equal(1, result.Menus);
    Assert.Equal(1, result.MenuItems);
  });

  [Fact]
  public Task TheSweepReportsAnItemOfAMenuThatThrows() => OnUi(() =>
  {
    var result = Sweep((_, owner) =>
    {
      var item = new InvokableMenuItem { Header = "Entry" };
      item.Click += (_, _) => throw new InvalidOperationException("item canary");
      owner.ContextMenu = new ContextMenu { Items = { item } };
    });

    Assert.True(Reports(result, "item canary", "'Entry'"));
  });

  [Fact]
  public Task TheSweepReportsAnExceptionPostedToTheDispatcher() => OnUi(() =>
  {
    var result = Sweep((button, _) =>
      button.Click += (_, _) => Dispatcher.UIThread.Post(() => throw new InvalidOperationException("post canary")));

    Assert.True(Reports(result, "post canary", "'Canary'"));
  });

  [Fact]
  public Task TheSweepReportsAFaultedFireAndForgetCommand() => OnUi(() =>
  {
    var result = Sweep((button, _) => button.Command =
      new RelayCommand(() => Task.FromException(new InvalidOperationException("task canary")).Forget()));

    Assert.True(Reports(result, "task canary", "'Canary'"));
  });

  [Fact]
  public Task TheSweepBlamesATargetForAnErrorThatSurfacesWhileItsViewCloses() => OnUi(() =>
  {
    var result = Sweep((button, _) =>
      button.DetachedFromVisualTree += (_, _) => throw new InvalidOperationException("teardown canary"));

    Assert.True(Reports(result, "teardown canary", "'Canary'"), string.Join(Environment.NewLine, result.Failures));
  });
}
