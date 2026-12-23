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
        return Launch(EngineExecutable.Editor, arguments, false, false, logFile: null);
    }

    public LaunchResult ExploreEngine(LaunchOptions options)
    {
        var arguments = new List<string>();
        AppendEditorOptions(arguments, options);
        return Launch(EngineExecutable.Editor, arguments, false, false, logFile: null);
    }

    public LaunchResult PlayProject(string projectFolder) =>
        Launch(EngineExecutable.Client, new List<string> { "--project", projectFolder }, false, false, logFile: null);

    // ECS3DServer is a console application, so it runs with its window hidden, and it stops when its input closes.
    // The hosted server is told where to log, since its path is reported long after the start while other servers
    // may be writing.
    public LaunchResult StartServer(string projectFolder, int port) =>
        Launch(
            EngineExecutable.Server,
            new List<string>
            {
                "--project", projectFolder, "--port", port.ToString(CultureInfo.InvariantCulture), "--control-stdin",
            },
            true,
            true,
            logFile: _userData.HostedServerLogFile(projectFolder, port));

    public LaunchResult JoinGame(string address, int port) =>
        Launch(
            EngineExecutable.Client,
            new List<string> { "--host", address, "--port", port.ToString(CultureInfo.InvariantCulture) },
            false,
            false,
            logFile: null);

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
        bool endWithLauncher,
        string? logFile)
    {
        if (!_engine.Found.TryGetValue(executable, out var path))
        {
            var missing = _engine.Missing.Where(item => item.Executable == executable).ToList();
            return LaunchResult.Failed(EngineLocation.Sentence(_engine.Folder, missing));
        }

        // Editors and clients pick a numbered log when another instance holds the plain name, so they keep their
        // default; an explicit file would also stop their spawned servers from getting a matching numbered log.
        var withLog = logFile is null
            ? arguments
            : arguments.Concat(new[] { "--log-file", Path.GetFullPath(logFile) }).ToList();

        try
        {
            var controlInput = executable == EngineExecutable.Server;
            var launch = new ProcessLaunch(path, withLog, _engine.Folder, hideWindow, endWithLauncher, controlInput);
            return LaunchResult.Started(_runner.Start(launch));
        }
        catch (ProcessStartException exception)
        {
            return LaunchResult.Failed(exception.Message);
        }
    }
}
