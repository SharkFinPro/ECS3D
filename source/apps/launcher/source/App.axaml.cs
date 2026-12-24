using System;
using System.Threading.Tasks;
using Avalonia;
using Avalonia.Controls.ApplicationLifetimes;
using Avalonia.Markup.Xaml;
using Avalonia.Threading;
using ECS3DLauncher.Services;
using ECS3DLauncher.Shell;

namespace ECS3DLauncher;

public class App : Application
{
    private readonly UnhandledErrorPolicy _errors =
        new(MainWindowViewModel.SharedLog, MainWindowViewModel.SharedLog.FilePath);

    public override void Initialize()
    {
        AvaloniaXamlLoader.Load(this);
        WatchUnhandledErrors();
#if DEBUG
        // Bridges to the standalone AvaloniaUI Developer Tools app; press F12
        // at runtime to connect the live inspector. Debug builds only.
        this.AttachDeveloperTools();
#endif
    }

    private void WatchUnhandledErrors()
    {
        Dispatcher.UIThread.UnhandledException += (_, e) => e.Handled = _errors.HandleUiException(e.Exception);
        AppDomain.CurrentDomain.UnhandledException +=
            (_, e) => _errors.LogBackgroundException("AppDomain", e.ExceptionObject);
        TaskScheduler.UnobservedTaskException +=
            (_, e) => _errors.LogBackgroundException("unobserved task", e.Exception);
        FireAndForget.Install(error => Dispatcher.UIThread.Post(() => _errors.HandleTaskException(error)));
    }

    // The restart runs on the UI thread; the hosted server is already refused by the running-app check, and
    // stopping it again is only a precaution.
    private static void ConnectUpdates(
        IClassicDesktopStyleApplicationLifetime desktop, MainWindow window, MainWindowViewModel viewModel,
        UpdateRecovery recovery)
    {
        viewModel.Restart.Exit = () => Dispatcher.UIThread.Invoke(() =>
        {
            viewModel.StopHosting();
            desktop.Shutdown();
        });
        var notice = UpdateStartup.Notice(desktop.Args ?? [], viewModel.Updates.Installed);
        window.Opened += (_, _) =>
        {
            if (notice is not null)
            {
                viewModel.ShowNotice(new LaunchNotice(notice, null) { IsInformational = true });
            }

            if (UpdateStartup.FailureNotice(recovery) is { } failure)
            {
                viewModel.ShowNotice(EarlyExitNotice.Failure(failure));
            }

            viewModel.Updates.StartAutomaticChecks();
        };
    }

    public override void OnFrameworkInitializationCompleted()
    {
        if (ApplicationLifetime is IClassicDesktopStyleApplicationLifetime desktop)
        {
            var recovery = UpdateStartup.Recover(AppContext.BaseDirectory, MainWindowViewModel.SharedLog);

            // Wire the view to its view model explicitly - no ViewLocator needed
            // while there is a single window.
            var viewModel = new MainWindowViewModel();
            var window = new MainWindow
            {
                DataContext = viewModel
            };
            desktop.MainWindow = window;
            _errors.ShowNotice = viewModel.ShowNotice;
            desktop.Exit += (_, _) =>
            {
                viewModel.Updates.Dispose();
                viewModel.StopHosting();
            };
            ConnectUpdates(desktop, window, viewModel, recovery);
        }

        base.OnFrameworkInitializationCompleted();
    }
}
