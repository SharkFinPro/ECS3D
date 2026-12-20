using System;
using System.Linq;
using System.Threading.Tasks;
using ECS3DLauncher.Services;

namespace ECS3DLauncher.Shell;

// The UPDATES settings: channel, automatic checks, the installed build and rolling back to the kept one.
public sealed partial class UpdateViewModel
{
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
}
