using System;
using System.Collections.Concurrent;
using System.Collections.Generic;
using System.Linq;
using System.Reflection;
using System.Windows.Input;
using Avalonia.Automation;
using Avalonia.Automation.Peers;
using Avalonia.Automation.Provider;
using Avalonia.Controls;
using Avalonia.Controls.Chrome;
using Avalonia.Controls.Primitives;
using Avalonia.Input;
using Avalonia.Styling;
using Avalonia.Threading;
using Avalonia.VisualTree;
using ECS3DLauncher.Services;
using ECS3DLauncher.Shared.Models;
using ECS3DLauncher.Shell;
using ECS3DLauncher.Tabs.Learn;
using ECS3DLauncher.Tabs.Library;
using ECS3DLauncher.Tabs.Projects;
using ECS3DLauncher.Tabs.Settings;

namespace ECS3DManagedTests;

// Collects what a press leaves behind outside the call itself. The AvaloniaHeadless and FireAndForget collections
// both disable parallelization, so xUnit runs them one at a time and the global reporter is ours alone.
internal sealed class ErrorSink : IDisposable
{
  private readonly ConcurrentQueue<Exception> _errors = new();

  public ErrorSink()
  {
    Dispatcher.UIThread.UnhandledException += OnUnhandled;
    FireAndForget.Install(_errors.Enqueue);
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

  private void OnUnhandled(object? sender, DispatcherUnhandledExceptionEventArgs e)
  {
    _errors.Enqueue(e.Exception);
    e.Handled = true;
  }
}

// A control under test in a shown window. The main window is its own view.
internal sealed class SmokeSubject : IDisposable
{
  private readonly Window _window;

  private SmokeSubject(Control view, Window window, SmokeRig? rig)
  {
    View = view;
    _window = window;
    _window.Closed += (_, _) => IsClosed = true;
    Rig = rig;
  }

  public Control View { get; }

  public SmokeRig? Rig { get; }

  public bool IsClosed { get; private set; }

  public static SmokeSubject Wrap(Control view, SmokeRig? rig = null)
  {
    var window = new Window { Width = 1200, Height = 2600, Content = view, RequestedThemeVariant = ThemeVariant.Dark };
    return Open(new SmokeSubject(view, window, rig));
  }

  // The window keeps the OS callbacks it installs over the rig's, as they are part of what is under test. The
  // headless platform's launcher and pickers do nothing and its clipboard is in memory.
  public static SmokeSubject ShowMain(SmokeScenario scenario, Action<MainWindow>? wire = null)
  {
    var rig = NewRig(scenario);
    var window = new MainWindow { DataContext = rig.Main, RequestedThemeVariant = ThemeVariant.Dark };
    wire?.Invoke(window);
    return Open(new SmokeSubject(window, window, rig));
  }

  public static SmokeSubject Show(SmokeScenario scenario)
  {
    var rig = NewRig(scenario);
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
    foreach (var owner in SmokeSweep.MenuOwners(View))
    {
      owner.ContextMenu!.Close();
    }

    // The main window asks instead of closing while a game is hosted.
    if (View is MainWindow)
    {
      Rig!.Main.StopHosting();
      Dispatcher.UIThread.RunJobs();
    }

    if (!IsClosed)
    {
      _window.Close();
    }
  }

  private static SmokeRig NewRig(SmokeScenario scenario)
  {
    var rig = new SmokeRig(scenario);
    rig.Main.ActiveNav = scenario.Nav;
    scenario.Adjust?.Invoke(rig.Main);
    return rig;
  }

  private static SmokeSubject Open(SmokeSubject subject)
  {
    subject._window.Show();
    Dispatcher.UIThread.RunJobs();
    subject._window.UpdateLayout();
    return subject;
  }
}

internal sealed record SweepResult(int Buttons, int Menus, int MenuItems, List<string> Failures);

internal static class SmokeSweep
{
  public static List<Control> Pressables(Control root) =>
    root.GetVisualDescendants()
      .OfType<Control>()
      .Where(control => control is Button or ToggleButton && control.TemplatedParent is null)
      .Where(control => control.IsEffectivelyVisible && control.IsEffectivelyEnabled)
      .ToList();

  public static List<Control> MenuOwners(Control root) =>
    root.GetVisualDescendants()
      .OfType<Control>()
      .Where(control => control.ContextMenu is not null && control.IsEffectivelyVisible)
      .ToList();

  public static List<MenuItem> OpenMenu(Control owner)
  {
    owner.ContextMenu!.Open(owner);
    Dispatcher.UIThread.RunJobs();
    return owner.ContextMenu.Items
      .OfType<MenuItem>()
      .Where(item => item.IsVisible && item.IsEffectivelyEnabled)
      .ToList();
  }

  public static void Press(Control control)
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

  public static object[] OwnersOf(SmokeSubject subject) => subject.Rig?.CommandOwners ?? [];

  public static string Describe(Control control, object[] owners)
  {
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
    return $"{control.GetType().Name} '{NameOf(control)}'"
      + (commandName is null ? "" : $" (command {commandName})")
      + (subject is null ? "" : $" on '{subject}'");
  }

  public static string MenuItemLabel(Control owner, MenuItem item, object[] owners) =>
    $"menu of {Describe(owner, owners)}: {Describe(item, owners)}";

  public static SweepResult Sweep(string name, Func<SmokeSubject> show)
  {
    using var errors = new ErrorSink();
    return new Sweeper(name, show, errors).Run();
  }

  private static string? NameOf(Control control)
  {
    var name = AutomationProperties.GetName(control);
    if (!string.IsNullOrEmpty(name))
    {
      return name;
    }

    return control switch
    {
      MenuItem { Header: string header } => header,
      ContentControl { Content: string text } => text,
      _ => control.GetVisualDescendants().OfType<TextBlock>().FirstOrDefault()?.Text,
    };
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
}

// Counts the targets in one fresh view, then presses each in a fresh view of its own, because a press changes
// state: it opens a dialog, removes a card, regenerates the items.
internal sealed class Sweeper(string name, Func<SmokeSubject> show, ErrorSink errors)
{
  // The ... buttons open their card's menu from a Click handler, so they have no command by design.
  private static readonly string[] ClickOnly = ["More actions"];

  private readonly List<string> _buttons = [];
  private readonly List<List<string>> _menus = [];
  private readonly List<string> _failures = [];

  public SweepResult Run()
  {
    Probe();
    for (var i = 0; i < _buttons.Count; i++)
    {
      PressButton(i);
    }

    for (var menu = 0; menu < _menus.Count; menu++)
    {
      for (var item = 0; item < _menus[menu].Count; item++)
      {
        PressMenuItem(menu, item);
      }
    }

    return new SweepResult(_buttons.Count, _menus.Count, _menus.Sum(items => items.Count), _failures);
  }

  private void Probe()
  {
    var subject = show();
    try
    {
      var owners = SmokeSweep.OwnersOf(subject);
      foreach (var control in SmokeSweep.Pressables(subject.View))
      {
        var label = SmokeSweep.Describe(control, owners);
        _buttons.Add(label);
        CheckBound(control, label);
      }

      foreach (var owner in SmokeSweep.MenuOwners(subject.View))
      {
        _menus.Add(SmokeSweep.OpenMenu(owner).Select(item => SmokeSweep.MenuItemLabel(owner, item, owners)).ToList());
        owner.ContextMenu!.Close();
      }
    }
    catch (Exception exception)
    {
      Fail("probe", exception);
    }

    Teardown("probe", subject);
  }

  private void CheckBound(Control control, string label)
  {
    // The caption buttons act on the window itself, from Click handlers.
    var caption = WindowDecorationProperties.GetElementRole(control) is WindowDecorationsElementRole.MinimizeButton
      or WindowDecorationsElementRole.MaximizeButton or WindowDecorationsElementRole.CloseButton;
    var clickOnly = caption || ClickOnly.Contains(AutomationProperties.GetName(control));
    if (control is Button { Command: null } and not ToggleButton && !clickOnly)
    {
      _failures.Add($"[{name}] {label}: a button with no command and no click handler by design does nothing");
    }
  }

  private void PressButton(int index) =>
    Attempt(
      _buttons[index],
      subject =>
      {
        var target = SmokeSweep.Pressables(subject.View).ElementAtOrDefault(index);
        return (target, target is null ? "" : SmokeSweep.Describe(target, SmokeSweep.OwnersOf(subject)));
      });

  private void PressMenuItem(int menu, int item) =>
    Attempt(
      _menus[menu][item],
      subject =>
      {
        var owner = SmokeSweep.MenuOwners(subject.View).ElementAtOrDefault(menu);
        var target = owner is null ? null : SmokeSweep.OpenMenu(owner).ElementAtOrDefault(item);
        var label = target is null ? "" : SmokeSweep.MenuItemLabel(owner!, target, SmokeSweep.OwnersOf(subject));
        return (target, label);
      });

  private void Attempt(string label, Func<SmokeSubject, (Control? Target, string Label)> find)
  {
    var subject = show();
    try
    {
      var (target, found) = find(subject);
      if (target is null || found != label)
      {
        var seen = target is null ? "nothing" : "'" + found + "'";
        _failures.Add($"[{name}] {label}: a fresh view has {seen} there");
      }
      else
      {
        SmokeSweep.Press(target);
        Dispatcher.UIThread.RunJobs();
      }
    }
    catch (Exception exception)
    {
      Fail(label, exception);
    }

    Teardown(label, subject);
  }

  // Errors the press queued and errors from closing the view are both this target's.
  private void Teardown(string label, SmokeSubject subject)
  {
    try
    {
      subject.Dispose();
      Dispatcher.UIThread.RunJobs();
      if (!subject.IsClosed)
      {
        _failures.Add($"[{name}] {label}: the window refused to close");
      }
    }
    catch (Exception exception)
    {
      _failures.Add($"[{name}] {label}: while closing the view: {exception}");
    }

    _failures.AddRange(errors.Drain().Select(error => $"[{name}] {label}: {error}"));
  }

  private void Fail(string label, Exception exception) => _failures.Add($"[{name}] {label}: {exception}");
}
