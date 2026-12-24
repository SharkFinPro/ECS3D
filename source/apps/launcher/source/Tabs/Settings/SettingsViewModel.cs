using System;
using System.Globalization;
using System.Threading.Tasks;
using CommunityToolkit.Mvvm.ComponentModel;
using CommunityToolkit.Mvvm.Input;
using ECS3DLauncher.Services;
using ECS3DLauncher.Shell;

namespace ECS3DLauncher.Tabs.Settings;

// State for the Settings tab: a thin wrapper over SettingsEditor, which decides, validates and saves.
// Text boxes commit on losing focus or Enter, other controls at once; the shell hears about the outcome through the applied callback.
public sealed class SettingsViewModel : ObservableObject
{
    private readonly SettingsEditor _editor;
    private readonly Action<SettingsUpdate> _applied;
    private readonly Action<string> _fail;
    private bool _browsing;
    private string _engineFolder;
    private string _projectsFolder;
    private string _portText;

    public SettingsViewModel(SettingsEditor editor, Action<SettingsUpdate> applied, Action<string> fail, string version)
        : this(editor, applied, fail, version, InertUpdates(editor))
    {
    }

    public SettingsViewModel(
        SettingsEditor editor, Action<SettingsUpdate> applied, Action<string> fail, string version, UpdateViewModel updates)
    {
        _editor = editor;
        Updates = updates;
        Version = version;
        _applied = applied;
        _fail = fail;
        _engineFolder = editor.EngineFolderText;
        _projectsFolder = editor.Current.ProjectsDirectory;
        _portText = editor.Current.HostPort.ToString(CultureInfo.InvariantCulture);
        BrowseEngineCommand = new RelayCommand(() => BrowseAsync(PickEngineFolder, path => EngineFolder = path).Forget());
        BrowseProjectsCommand = new RelayCommand(() => BrowseAsync(PickProjectsFolder, path => ProjectsFolder = path).Forget());
        ResetEngineCommand = new RelayCommand(() => EngineFolder = "");
    }

    public string Version { get; }

    public UpdateViewModel Updates { get; }

    // Set by the view, which owns the OS folder picker.
    public Func<Task<string?>>? PickEngineFolder { get; set; }

    public Func<Task<string?>>? PickProjectsFolder { get; set; }

    // True while a folder picker this tab opened has not returned.
    public bool IsBrowsing => _browsing;

    public IRelayCommand BrowseEngineCommand { get; }
    public IRelayCommand BrowseProjectsCommand { get; }
    public IRelayCommand ResetEngineCommand { get; }

    public string EngineFolder
    {
        get => _engineFolder;
        set
        {
            if (!SetProperty(ref _engineFolder, value))
            {
                return;
            }

            _applied(_editor.SetEngineDirectory(value));
            OnPropertyChanged(nameof(EngineFoundText));
            OnPropertyChanged(nameof(EngineMissingText));
            OnPropertyChanged(nameof(HasEngineMissing));
            OnPropertyChanged(nameof(EngineError));
            OnPropertyChanged(nameof(HasEngineError));
        }
    }

    public string? EngineFoundText => _editor.EngineFoundText;
    public string? EngineMissingText => _editor.EngineMissingText;
    public bool HasEngineMissing => EngineMissingText is not null;
    public string? EngineError => _editor.EngineError;
    public bool HasEngineError => EngineError is not null;

    public string ProjectsFolder
    {
        get => _projectsFolder;
        set
        {
            if (!SetProperty(ref _projectsFolder, value))
            {
                return;
            }

            _applied(_editor.SetProjectsDirectory(value));
            var shown = _editor.Current.ProjectsDirectory;
            SetProperty(ref _projectsFolder, shown);
        }
    }

    public bool EditorConsole
    {
        get => _editor.Current.EditorConsole;
        set => Change(_editor.SetEditorConsole(value), nameof(EditorConsole));
    }

    public bool ServerConsole
    {
        get => _editor.Current.ServerConsole;
        set => Change(_editor.SetServerConsole(value), nameof(ServerConsole));
    }

    public bool CloseAfterOpen
    {
        get => _editor.Current.CloseAfterOpen;
        set => Change(_editor.SetCloseAfterOpen(value), nameof(CloseAfterOpen));
    }

    public string PortText
    {
        get => _portText;
        set
        {
            if (!SetProperty(ref _portText, value))
            {
                return;
            }

            _applied(_editor.SetHostPort(value));
            OnPropertyChanged(nameof(PortError));
            OnPropertyChanged(nameof(HasPortError));
        }
    }

    public string? PortError => _editor.PortError;
    public bool HasPortError => PortError is not null;

    public string LastJoinText => _editor.LastJoinText;

    public void RefreshLastJoin() => OnPropertyChanged(nameof(LastJoinText));

    private static UpdateViewModel InertUpdates(SettingsEditor editor) =>
        new(UpdateCoordinatorFactory.Inert(), editor, _ => { }, action => action(), _ => { }, (_, _) => { }, () => null);

    private void Change(SettingsUpdate update, string property)
    {
        _applied(update);
        OnPropertyChanged(property);
    }

    // A cancelled picker returns null and changes nothing; a second Browse while one is open is ignored.
    private async Task BrowseAsync(Func<Task<string?>>? pick, Action<string> choose)
    {
        if (_browsing || pick is null)
        {
            return;
        }

        _browsing = true;
        try
        {
            var path = await pick();
            if (!string.IsNullOrEmpty(path))
            {
                choose(path);
            }
        }
        catch (Exception exception) when (exception is not OperationCanceledException)
        {
            _fail($"Could not open the folder picker: {exception.Message}");
        }
        finally
        {
            _browsing = false;
        }
    }
}
