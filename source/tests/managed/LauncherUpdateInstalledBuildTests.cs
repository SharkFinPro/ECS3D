using ECS3DLauncher.Services;
using Xunit;

namespace ECS3DManagedTests;

public class LauncherUpdateInstalledBuildTests
{
  private const string AppDir = "/app";

  private const string Valid =
    """{"name":"ECS3D","channel":"nightly","version":"0.1.0+nightly.20261219.26","tag":"nightly-20261219.26","platform":"linux-x64","commit":"abc"}""";

  private static (FakeFileSystem, RecordingLauncherLog) Rig(string contents)
  {
    var fileSystem = new FakeFileSystem();
    fileSystem.Seed(System.IO.Path.Combine(AppDir, InstalledBuild.FileName), contents);
    return (fileSystem, new RecordingLauncherLog());
  }

  [Fact]
  public void Read_returns_the_record_for_a_valid_file()
  {
    var (fileSystem, log) = Rig(Valid);
    var build = InstalledBuild.Read(fileSystem, log, AppDir);
    Assert.Equal(new InstalledBuild("ECS3D", "nightly", "0.1.0+nightly.20261219.26", "nightly-20261219.26", "linux-x64", "abc"), build);
    Assert.Empty(log.Warnings);
  }

  [Fact]
  public void Read_returns_null_without_a_warning_when_the_file_is_missing()
  {
    var log = new RecordingLauncherLog();
    Assert.Null(InstalledBuild.Read(new FakeFileSystem(), log, AppDir));
    Assert.Empty(log.Warnings);
  }

  [Theory]
  [InlineData("{not json", "")]
  [InlineData("[]", "not a JSON object")]
  [InlineData("null", "not a JSON object")]
  [InlineData("""{"name":"ECS3D","name":"again"}""", "")]
  public void Read_returns_null_with_one_warning_for_an_unusable_document(string contents, string reason)
  {
    var (fileSystem, log) = Rig(contents);
    Assert.Null(InstalledBuild.Read(fileSystem, log, AppDir));
    var warning = Assert.Single(log.Warnings);
    Assert.Contains(InstalledBuild.FileName, warning);
    Assert.Contains(reason, warning);
  }

  [Theory]
  [InlineData("name")]
  [InlineData("channel")]
  [InlineData("version")]
  [InlineData("tag")]
  [InlineData("platform")]
  [InlineData("commit")]
  public void Read_returns_null_with_one_warning_naming_a_missing_numeric_or_empty_field(string field)
  {
    var valid = Valid;
    var quoted = $"\"{field}\":\"";
    var start = valid.IndexOf(quoted, System.StringComparison.Ordinal);
    var end = valid.IndexOf('"', start + quoted.Length);
    var original = valid.Substring(start, end + 1 - start);
    Assert.NotNull(InstalledBuild.Read(Rig(valid).Item1, new RecordingLauncherLog(), AppDir));

    foreach (var broken in new[] { "", $"\"{field}\":7", $"\"{field}\":\"\"" })
    {
      var contents = valid.Replace(original, broken).Replace(",,", ",").Replace("{,", "{").Replace(",}", "}");
      var (fileSystem, log) = Rig(contents);
      Assert.Null(InstalledBuild.Read(fileSystem, log, AppDir));
      var warning = Assert.Single(log.Warnings);
      Assert.Contains($"'{field}'", warning);
    }
  }

  [Fact]
  public void Read_returns_null_with_one_warning_when_the_file_cannot_be_read()
  {
    var (fileSystem, log) = Rig(Valid);
    fileSystem.FailReads = true;
    Assert.Null(InstalledBuild.Read(fileSystem, log, AppDir));
    Assert.Contains("read failed", Assert.Single(log.Warnings));
  }
}