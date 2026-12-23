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
}
