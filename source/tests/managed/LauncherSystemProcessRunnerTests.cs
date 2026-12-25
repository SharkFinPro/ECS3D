using System;
using System.IO;
using System.Threading;
using System.Threading.Tasks;
using ECS3DLauncher.Services;
using Xunit;

namespace ECS3DManagedTests;

public class LauncherSystemProcessRunnerTests
{
  // A program that copies its input and exits with 0 when the input ends.
  private static ProcessLaunch CopiesItsInput() =>
    OperatingSystem.IsWindows()
      ? new ProcessLaunch("findstr.exe", ["/v", "zzz"], Path.GetTempPath(), true, false, true)
      : new ProcessLaunch("/bin/cat", [], Path.GetTempPath(), true, false, true);

  [Fact]
  public async Task AnOrderlyStopEndsAChildThroughItsInput()
  {
    using var process = new SystemProcessRunner().Start(CopiesItsInput());
    Assert.False(process.HasExited);

    await process.StopAsync(TimeSpan.FromSeconds(30));

    // A killed child would not report success.
    Assert.Equal(0, await process.WaitForExitAsync(CancellationToken.None));
  }

  // A program that writes its input, byte for byte, to a file, and then creates the .done file.
  private static ProcessLaunch SavesItsInput(string file)
  {
    if (!OperatingSystem.IsWindows())
    {
      return new ProcessLaunch(
        "/bin/sh", ["-c", "cat > \"$0\"; : > \"$0.done\"", file], Path.GetTempPath(), true, false, true);
    }

    var quoted = file.Replace("'", "''");
    var script = $"$file = [IO.File]::Create('{quoted}'); [Console]::OpenStandardInput().CopyTo($file); "
      + $"$file.Close(); [IO.File]::Create('{quoted}.done').Close()";
    return new ProcessLaunch(
      "powershell.exe", ["-NoProfile", "-Command", script], Path.GetTempPath(), true, false, true);
  }

  [Fact]
  public async Task AControlledChildReceivesOneEmptyTokenLineAndNothingElse()
  {
    var file = Path.Combine(Path.GetTempPath(), "ecs3d-stdin-" + Guid.NewGuid().ToString("N"));
    try
    {
      using var process = new SystemProcessRunner().Start(SavesItsInput(file));

      await process.StopAsync(TimeSpan.FromSeconds(60));

      Assert.Equal(0, await process.WaitForExitAsync(CancellationToken.None));
      Assert.Equal("\n"u8.ToArray(), File.ReadAllBytes(file));
    }
    finally
    {
      File.Delete(file);
      File.Delete(file + ".done");
    }
  }

  [Fact]
  public async Task DisposingAControlledChildEndsItsInput()
  {
    var file = Path.Combine(Path.GetTempPath(), "ecs3d-stdin-" + Guid.NewGuid().ToString("N"));
    try
    {
      new SystemProcessRunner().Start(SavesItsInput(file)).Dispose();

      for (var i = 0; i < 600 && !File.Exists(file + ".done"); i++)
      {
        await Task.Delay(100);
      }

      Assert.True(File.Exists(file + ".done"));
    }
    finally
    {
      File.Delete(file);
      File.Delete(file + ".done");
    }
  }
}
