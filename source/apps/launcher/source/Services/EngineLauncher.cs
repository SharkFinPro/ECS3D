using System.Collections.Generic;
using System.Globalization;
using System.IO;
using System.Linq;

namespace ECS3DLauncher.Services;

public sealed class EngineLauncher
{
    private readonly IProcessRunner _runner;
    private readonly EngineLocation _engine;
    private readonly UserDataDirectory _userData;

    public EngineLauncher(IProcessRunner runner, EngineLocation engine, UserDataDirectory userData)
    {
        _runner = runner;
        _engine = engine;
        _userData = userData;
    }

    public LaunchResult OpenProject(string projectFolder, LaunchOptions options)
    {
        var arguments = new List<string> { "--project", projectFolder };
        AppendEditorOptions(arguments, options);
        return Launch(EngineExecutable.Editor, arguments, false, false);
    }

    public LaunchResult ExploreEngine(LaunchOptions options)
    {
        var arguments = new List<string>();
        AppendEditorOptions(arguments, options);
        return Launch(EngineExecutable.Editor, arguments, false, false);
    }

    public LaunchResult PlayProject(string projectFolder) =>
        Launch(EngineExecutable.Client, new List<string> { "--project", projectFolder }, false, false);

    // ECS3DServer is a console application, so it runs with its window hidden.
    public LaunchResult StartServer(string projectFolder, int port) =>
        Launch(
            EngineExecutable.Server,
            new List<string> { "--project", projectFolder, "--port", port.ToString(CultureInfo.InvariantCulture) },
            true,
            true);

    public LaunchResult JoinGame(string address, int port) =>
        Launch(
            EngineExecutable.Client,
            new List<string> { "--host", address, "--port", port.ToString(CultureInfo.InvariantCulture) },
            false,
            false);

    private static void AppendEditorOptions(List<string> arguments, LaunchOptions options)
    {
        if (options.EditorConsole)
        {
            arguments.Add("--console");
        }

        if (options.ServerConsole)
        {
            arguments.Add("--server-console");
        }
    }

    private LaunchResult Launch(
        EngineExecutable executable,
        IReadOnlyList<string> arguments,
        bool hideWindow,
        bool endWithLauncher)
    {
        if (!_engine.Found.TryGetValue(executable, out var path))
        {
            var missing = _engine.Missing.Where(item => item.Executable == executable).ToList();
            return LaunchResult.Failed(EngineLocation.Sentence(_engine.Folder, missing));
        }

        // An explicit log file keeps the log the launcher reports in sync with the one the app writes: an app
        // that picks its own default file may use a numbered one when another instance holds the plain name.
        var withLog = arguments.Concat(
            new[] { "--log-file", Path.GetFullPath(_userData.LogFile(executable)) }).ToList();

        try
        {
            var launch = new ProcessLaunch(path, withLog, _engine.Folder, hideWindow, endWithLauncher);
            return LaunchResult.Started(_runner.Start(launch));
        }
        catch (ProcessStartException exception)
        {
            return LaunchResult.Failed(exception.Message);
        }
    }
}
