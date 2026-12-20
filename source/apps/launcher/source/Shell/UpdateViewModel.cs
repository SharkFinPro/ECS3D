using System;
using System.Collections.Generic;
using System.Linq;
using System.Threading;
using System.Threading.Tasks;
using CommunityToolkit.Mvvm.ComponentModel;
using CommunityToolkit.Mvvm.Input;
using ECS3DLauncher.Services;

namespace ECS3DLauncher.Shell;

public sealed record UpdateChannelItem(UpdateChannel Channel, string DisplayName, bool IsEnabled)
{
    public string Label => IsEnabled ? DisplayName : DisplayName + " (coming later)";
}

// Shell state for self-updates: the banner offering a newer build, the UPDATES settings and the timer that checks.
// Check and update never overlap; everything here runs on the UI thread.
public sealed class UpdateViewModel : ObservableObject
{
    public static readonly TimeSpan StartupDelay = TimeSpan.FromSeconds(10);
    public static readonly TimeSpan CheckInterval = TimeSpan.FromHours(12);
    public static readonly TimeSpan RestartWait = TimeSpan.FromSeconds(20);

    private readonly UpdateCoordinator _coordinator;
    private readonly SettingsEditor _settings;
    private readonly Action<SettingsUpdate> _applied;
    private readonly Action<Action> _post;
    private readonly Action<LaunchNotice> _notify;
    private readonly Action<PromptRequest, Action<bool>> _ask;
    private readonly Func<string?> _hold;
    private readonly CancellationTokenSource _lifetime = new();
    private UpdateOffer? _offer;
    private string? _laterTag;
    private bool _isBusy;
    private bool _isWorking;
    private bool _restartNeeded;
    private double _progressFraction;
    private string _progressText = "";
    private string? _blockedText;
    private string _statusText;
    private CancellationTokenSource? _updateCancel;

    public UpdateViewModel(
        UpdateCoordinator coordinator,
        SettingsEditor settings,
        Action<SettingsUpdate> applied,
        Action<Action> post,
        Action<LaunchNotice> notify,
        Action<PromptRequest, Action<bool>> ask)
        : this(coordinator, settings, applied, post, notify, ask, () => null)
    {
    }

    // hold names what stops an update right now (a hosted game, a project being created), or returns null.
    public UpdateViewModel(
        UpdateCoordinator coordinator,
        SettingsEditor settings,
        Action<SettingsUpdate> applied,
        Action<Action> post,
        Action<LaunchNotice> notify,
        Action<PromptRequest, Action<bool>> ask,
        Func<string?> hold)
    {
        _coordinator = coordinator;
        _settings = settings;
        _applied = applied;
        _post = post;
        _notify = notify;
        _ask = ask;
        _hold = hold;
        Channels = UpdateChannels.All.Select(info => new UpdateChannelItem(info.Channel, info.DisplayName, info.Available)).ToList();
        _statusText = coordinator.Installed is null ? DevelopmentBuildText : "";
        UpdateCommand = new RelayCommand(() => UpdateAsync().Forget(), () => CanUpdate);
        RetryCommand = new RelayCommand(() => UpdateAsync().Forget(), () => CanUpdate && IsBlocked);
        LaterCommand = new RelayCommand(Later, () => HasOffer && CanDismiss);
        SkipCommand = new RelayCommand(Skip, () => HasOffer && CanDismiss);
        CancelCommand = new RelayCommand(() => _updateCancel?.Cancel(), () => IsBusy);
        CheckNowCommand = new RelayCommand(() => CheckNowAsync().Forget(), () => !_isWorking && !_restartNeeded);
        RollBackCommand = new RelayCommand(AskRollBack, () => !_isWorking && !_restartNeeded && _coordinator.CanRollBack);
    }

    private static string DevelopmentBuildText =>
        "Updates are available only in a downloaded package; this is a development build.";

    // The delay behind the automatic checks; tests replace it.
    public Func<TimeSpan, CancellationToken, Task> Delay { get; set; } = Task.Delay;

    public IReadOnlyList<UpdateChannelItem> Channels { get; }

    public IRelayCommand UpdateCommand { get; }
    public IRelayCommand RetryCommand { get; }
    public IRelayCommand LaterCommand { get; }
    public IRelayCommand SkipCommand { get; }
    public IRelayCommand CancelCommand { get; }
    public IRelayCommand CheckNowCommand { get; }
    public IRelayCommand RollBackCommand { get; }

    public bool HasBanner => _restartNeeded || HasOffer;

    // The update is installed but the launcher did not restart into it; nothing more can be offered until it does.
    public bool IsRestartNeeded => _restartNeeded;

    public string BannerText => _restartNeeded
        ? UpdateText.RestartNeeded
        : _offer is { } offer
            ? $"ECS3D {UpdateText.Build(offer.Tag)} is available. You have {UpdateText.Build(offer.InstalledTag)}."
            : "";

    public bool IsBusy
    {
        get => _isBusy;
        private set
        {
            if (SetProperty(ref _isBusy, value))
            {
                OnPropertyChanged(nameof(IsIdle));
                OnPropertyChanged(nameof(CanOfferUpdate));
                OnPropertyChanged(nameof(CanDismiss));
                RefreshCommands();
            }
        }
    }

    public bool IsIdle => !IsBusy;

    public double ProgressFraction
    {
        get => _progressFraction;
        private set => SetProperty(ref _progressFraction, value);
    }

    public string ProgressText
    {
        get => _progressText;
        private set => SetProperty(ref _progressText, value);
    }

    public string? BlockedText
    {
        get => _blockedText;
        private set
        {
            if (SetProperty(ref _blockedText, value))
            {
                OnPropertyChanged(nameof(IsBlocked));
                OnPropertyChanged(nameof(CanOfferUpdate));
                RefreshCommands();
            }
        }
    }

    public bool IsBlocked => BlockedText is not null;

    // The plain Update button shows only while nothing blocks it and nothing is running.
    public bool CanOfferUpdate => IsIdle && !IsBlocked && !_restartNeeded;

    // Later and Skip this version show while an offer waits and nothing runs.
    public bool CanDismiss => IsIdle && !_restartNeeded;

    public string StatusText
    {
        get => _statusText;
        private set => SetProperty(ref _statusText, value);
    }

    public UpdateChannelItem SelectedChannel
    {
        get => Channels.First(item => item.Channel == _settings.Current.UpdateChannel);
        set
        {
            if (value is not { IsEnabled: true } || value.Channel == _settings.Current.UpdateChannel)
            {
                OnPropertyChanged(nameof(SelectedChannel));
                return;
            }

            _applied(_settings.SetUpdateChannel(value.Channel));
            OnPropertyChanged(nameof(SelectedChannel));
            if (!_isWorking)
            {
                ClearOffer();
                CheckNowAsync().Forget();
            }
        }
    }

    public bool CheckAutomatically
    {
        get => _settings.Current.CheckForUpdates;
        set
        {
            _applied(_settings.SetCheckForUpdates(value));
            OnPropertyChanged(nameof(CheckAutomatically));
        }
    }

    public string InstalledText => _coordinator.Installed is { } build
        ? $"{UpdateText.Build(build.Tag)} (version {build.Version})"
        : "Development build";

    public InstalledBuild? Installed => _coordinator.Installed;

    public bool HasRollBack => _coordinator.CanRollBack;

    public string RollBackText => _coordinator.PreviousBuild is { } previous
        ? "Roll back to " + UpdateText.Build(previous.Tag)
        : "Roll back to the previous build";

    private bool HasOffer => _offer is { } offer && offer.Tag != _laterTag;

    private bool CanUpdate => _offer is not null && !_isWorking && !_restartNeeded;

    // Checks shortly after startup and then every twelve hours, until Stop. Does nothing for a development build.
    public void StartAutomaticChecks()
    {
        if (_coordinator.Installed is not null)
        {
            AutomaticChecksAsync(_lifetime.Token).Forget();
        }
    }

    public void Stop()
    {
        _lifetime.Cancel();
        _updateCancel?.Cancel();
    }

    public Task CheckNowAsync() => CheckAsync(manual: true);

    public async Task UpdateAsync()
    {
        if (_offer is not { } offer || _isWorking || _restartNeeded)
        {
            return;
        }

        if (_hold() is { } reason)
        {
            BlockedText = UpdateText.Held(reason, "update");
            return;
        }

        BeginWork();
        BlockedText = null;
        IsBusy = true;
        ProgressFraction = 0;
        ProgressText = "Starting...";
        using var cancel = CancellationTokenSource.CreateLinkedTokenSource(_lifetime.Token);
        _updateCancel = cancel;
        var progress = new PostedProgress(_post, Report);
        UpdateApplyResult? result = null;
        try
        {
            result = await _coordinator.UpdateAsync(offer, progress, cancel.Token);
        }
        finally
        {
            _updateCancel = null;
            if (result is null)
            {
                IsBusy = false;
                EndWork();
            }
        }

        ShowOutcome(result, isUpdate: true);
        RecheckIfChannelChanged(offer.Channel);
    }
    private async Task AutomaticChecksAsync(CancellationToken token)
    {
        try
        {
            await Delay(StartupDelay, token);
            while (!token.IsCancellationRequested)
            {
                if (CheckAutomatically)
                {
                    await CheckAsync(manual: false);
                }

                await Delay(CheckInterval, token);
            }
        }
        catch (OperationCanceledException)
        {
            return;
        }
    }

    // A manual check shows an offer the user skipped or put off; an automatic one leaves it hidden.
    private async Task CheckAsync(bool manual)
    {
        if (_isWorking || _restartNeeded)
        {
            return;
        }

        BeginWork();
        StatusText = "Checking...";
        var stale = false;
        try
        {
            stale = !await CheckOnceAsync(manual);
        }
        catch (OperationCanceledException)
        {
            // The launcher is closing; the answer is no longer wanted.
        }
        finally
        {
            EndWork();
        }

        if (stale)
        {
            await CheckAsync(manual);
        }
    }

    // False when the channel changed while the answer was on its way: it belongs to the old channel and is dropped.
    private async Task<bool> CheckOnceAsync(bool manual)
    {
        var channel = _settings.Current.UpdateChannel;
        var result = await RunCheckAsync();
        if (channel != _settings.Current.UpdateChannel)
        {
            ClearOffer();
            return false;
        }

        if (manual)
        {
            _laterTag = null;
        }

        ApplyCheck(result, manual);
        return true;
    }

    private async Task<UpdateCheckResult> RunCheckAsync()
    {
        try
        {
            return await _coordinator.CheckAsync(_lifetime.Token);
        }
        catch (Exception ex) when (ex is not OperationCanceledException)
        {
            return UpdateCheckResult.Failure(ex.Message);
        }
    }

    // Only a check that found the build current or skipped takes an offer away; one that failed or could not look
    // leaves what is on screen alone.
    private void ApplyCheck(UpdateCheckResult result, bool manual)
    {
        StatusText = UpdateText.CheckStatus(
            result, manual, UpdateChannels.Info(_settings.Current.UpdateChannel).DisplayName, DevelopmentBuildText);
        switch (result.Status)
        {
            case UpdateCheckStatus.Available:
                ReplaceOffer(result.Offer);
                break;
            case UpdateCheckStatus.Skipped:
                ReplaceOffer(manual ? result.Offer : null);
                break;
            case UpdateCheckStatus.UpToDate:
                ReplaceOffer(null);
                break;
        }

        RefreshBanner();
    }

    private void ReplaceOffer(UpdateOffer? offer)
    {
        if (!Equals(offer, _offer))
        {
            BlockedText = null;
        }

        _offer = offer;
    }

    private void ClearOffer()
    {
        ReplaceOffer(null);
        RefreshBanner();
    }

    // The channel changed while an update ran, so the offer that was shown belongs to the old channel.
    private void RecheckIfChannelChanged(UpdateChannel offered)
    {
        if (_isWorking || _restartNeeded || offered == _settings.Current.UpdateChannel)
        {
            return;
        }

        ClearOffer();
        CheckNowAsync().Forget();
    }
    private void ShowOutcome(UpdateApplyResult result, bool isUpdate)
    {
        var action = isUpdate ? "update" : "roll back";
        var notRestarted = false;
        switch (result.Status)
        {
            case UpdateApplyStatus.Restarting:
                ProgressText = "Restarting...";
                WatchRestartAsync().Forget();
                return;
            case UpdateApplyStatus.Blocked:
                ShowBlocked(UpdateText.Blocked(result.Running!, action), isUpdate);
                break;
            case UpdateApplyStatus.Failed:
                _notify(EarlyExitNotice.Failure(FailureText(action, result.Error)));
                break;
            case UpdateApplyStatus.InstalledNotRestarted:
                _notify(EarlyExitNotice.Failure(result.Error ?? UpdateText.RestartNeeded));
                notRestarted = true;
                break;
        }

        IsBusy = false;
        EndWork();
        if (notRestarted)
        {
            EnterRestartNeeded();
        }
    }

    // The launcher normally exits as soon as the new one starts; if it is still here, the restart did not happen.
    private async Task WatchRestartAsync()
    {
        try
        {
            await Delay(RestartWait, _lifetime.Token);
        }
        catch (OperationCanceledException)
        {
            return;
        }

        IsBusy = false;
        EndWork();
        EnterRestartNeeded();
    }

    private void EnterRestartNeeded()
    {
        _restartNeeded = true;
        StatusText = UpdateText.RestartNeeded;
        ClearOffer();
        OnPropertyChanged(nameof(IsRestartNeeded));
        OnPropertyChanged(nameof(CanOfferUpdate));
        OnPropertyChanged(nameof(CanDismiss));
        RefreshBanner();
    }

    // The banner keeps its Try again button for an update; a rollback has no banner, so it is a toast.
    private void ShowBlocked(string text, bool isUpdate)
    {
        if (isUpdate)
        {
            BlockedText = text;
            return;
        }

        _notify(EarlyExitNotice.Failure(text));
    }

    private static string FailureText(string action, string? error) =>
        $"Could not {action}: {error}";
    private void Later()
    {
        if (_offer is { } offer)
        {
            _laterTag = offer.Tag;
            RefreshBanner();
        }
    }

    private void Skip()
    {
        if (_offer is not { } offer)
        {
            return;
        }

        _applied(_coordinator.Skip(offer));
        StatusText = $"Skipped {UpdateText.Build(offer.Tag)} - Check now shows it again.";
        ClearOffer();
    }

    private void AskRollBack()
    {
        if (_isWorking || _coordinator.PreviousBuild is not { } previous)
        {
            return;
        }

        var current = _coordinator.Installed is { } installed ? UpdateText.Build(installed.Tag) : "this build";
        _ask(
            new PromptRequest(
                "Roll back?",
                $"Go back to {UpdateText.Build(previous.Tag)}? The launcher restarts, and {current} is not offered again until a newer build exists.",
                "Roll back",
                "Cancel"),
            confirmed =>
            {
                if (confirmed)
                {
                    RollBackAsync().Forget();
                }
            });
    }

    // The swap moves a whole install folder, so it runs off the UI thread like the update does.
    private async Task RollBackAsync()
    {
        if (_isWorking || _restartNeeded)
        {
            return;
        }

        if (_hold() is { } reason)
        {
            _notify(EarlyExitNotice.Failure(UpdateText.Held(reason, "roll back")));
            return;
        }

        var status = StatusText;
        BeginWork();
        IsBusy = true;
        ProgressFraction = 1;
        ProgressText = "Rolling back...";
        StatusText = ProgressText;
        UpdateApplyResult? result = null;
        try
        {
            result = await Task.Run(_coordinator.RollBack);
        }
        finally
        {
            if (result is null)
            {
                IsBusy = false;
                EndWork();
            }
        }

        ShowOutcome(result, isUpdate: false);
        if (result.Status != UpdateApplyStatus.Restarting && !_restartNeeded)
        {
            StatusText = status;
        }
    }

    private void Report(DownloadProgress progress)
    {
        ProgressFraction = progress.Fraction;
        ProgressText = UpdateText.Progress(progress);
    }

    private void BeginWork()
    {
        _isWorking = true;
        RefreshCommands();
    }

    private void EndWork()
    {
        _isWorking = false;
        RefreshCommands();
        OnPropertyChanged(nameof(HasRollBack));
        OnPropertyChanged(nameof(RollBackText));
    }

    private void RefreshBanner()
    {
        OnPropertyChanged(nameof(HasBanner));
        OnPropertyChanged(nameof(BannerText));
        RefreshCommands();
    }

    private void RefreshCommands()
    {
        UpdateCommand.NotifyCanExecuteChanged();
        RetryCommand.NotifyCanExecuteChanged();
        LaterCommand.NotifyCanExecuteChanged();
        SkipCommand.NotifyCanExecuteChanged();
        CancelCommand.NotifyCanExecuteChanged();
        CheckNowCommand.NotifyCanExecuteChanged();
        RollBackCommand.NotifyCanExecuteChanged();
    }

    private sealed class PostedProgress(Action<Action> post, Action<DownloadProgress> report) : IProgress<DownloadProgress>
    {
        public void Report(DownloadProgress value) => post(() => report(value));
    }
}
