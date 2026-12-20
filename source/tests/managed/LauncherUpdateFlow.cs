using System;
using System.Collections.Generic;
using System.IO;
using System.IO.Compression;
using System.Security.Cryptography;
using System.Text;
using System.Threading;
using System.Threading.Tasks;
using ECS3DLauncher.Services;
using Xunit;

namespace ECS3DManagedTests;

internal sealed class UpdateFlow : IDisposable
{
  public const string OldTag = "nightly-20261218.5";
  public const string NewTag = "nightly-20261219.26";
  public const string Platform = "linux-x64";

  public UpdateRig Rig { get; } = new();
  public string Work { get; } = Path.Combine(Path.GetTempPath(), "ecs3d-coordinator-" + Guid.NewGuid().ToString("N"));
  public ArchiveHttp Http { get; } = new();
  public List<string> Relaunches { get; } = [];
  public List<string?> Skipped { get; } = [];
  public IReadOnlyDictionary<string, string> Untouched { get; }
  public LauncherSettings Settings { get; set; } = new();
  public ProcessEntry[] Running { get; set; } = [];
  public Func<int, ProcessEntry[]>? RunningByCall { get; set; }

  public UpdateFlow()
  {
    Directory.CreateDirectory(Work);
    File.WriteAllText(Path.Combine(Rig.Root, "build.json"), BuildJson(OldTag, Platform));
    Untouched = Rig.Current();
  }

  public void Dispose()
  {
    Rig.Dispose();
    if (Directory.Exists(Work))
    {
      Directory.Delete(Work, recursive: true);
    }
  }

  private static string BuildJson(string tag, string platform) =>
    $$"""{"name":"ECS3D","channel":"nightly","version":"0.1.0","tag":"{{tag}}","platform":"{{platform}}","commit":"{{ManifestSamples.Commit}}"}""";

  public UpdateOffer Offer(string packageTag = NewTag, string platform = Platform, string? sha = null, bool withBuildFile = true)
  {
    var path = Path.Combine(Work, "package-" + Guid.NewGuid().ToString("N") + ".zip");
    using (var archive = ZipFile.Open(path, ZipArchiveMode.Create))
    {
      Add(archive, "ECS3D-pkg/a.txt", "new-a");
      Add(archive, "ECS3D-pkg/" + Rig.Layout.LauncherFileName, "new-launcher");
      if (withBuildFile)
      {
        Add(archive, "ECS3D-pkg/build.json", BuildJson(packageTag, platform));
      }
    }

    var bytes = File.ReadAllBytes(path);
    var url = new Uri("https://example.test/" + NewTag + "/pkg.zip");
    Http.Serve(url, bytes);
    var package = new ManifestPackage(
      "ECS3D-" + NewTag + "-" + Platform + ".zip", url, sha ?? Convert.ToHexStringLower(SHA256.HashData(bytes)), bytes.Length);
    return new UpdateOffer(UpdateChannel.Nightly, NewTag, "0.1.0+" + NewTag, OldTag, package);
  }

  private static void Add(ZipArchive archive, string name, string text)
  {
    using var writer = new StreamWriter(archive.CreateEntry(name).Open(), new UTF8Encoding(false));
    writer.Write(text);
  }

  // The feed a check sees: the offer's package, so a later update downloads the archive the offer built.
  public FakeUpdateFeed Feed(UpdateOffer offer) =>
    new(UpdateChannel.Nightly, new FeedRelease(
      offer.Tag, offer.Version,
      new ReleaseManifest(
        1, "nightly", offer.Version, offer.Tag, ManifestSamples.Commit,
        new Dictionary<string, ManifestPackage> { [Platform] = offer.Package })));

  public UpdateCoordinator Coordinator(string runningTag = OldTag, bool packaged = true, IUpdateFeed? feed = null,
    Action<IReadOnlyList<string>>? relaunch = null, SettingsEditor? editor = null, string? platform = Platform,
    Func<string, string, CancellationToken, string>? extract = null)
  {
    var processes = new ScriptedProcessList(call => RunningByCall?.Invoke(call) ?? Running);
    var checker = new UpdateChecker(_ => feed ?? new FakeUpdateFeed(UpdateChannel.Nightly, UpdateSamples.Release(NewTag)), platform);
    return new UpdateCoordinator(new UpdateCoordinatorServices
    {
      Installed = packaged ? UpdateSamples.Installed(runningTag) : null,
      Layout = Rig.Layout,
      Checker = checker,
      Http = Http,
      Downloader = new PackageDownloader(),
      Installer = Rig.Installer(),
      Processes = processes,
      Files = new PhysicalFileSystem(),
      Os = HostOsDetector.Current(),
      Platform = platform,
      Log = Rig.Log,
      Settings = () => editor?.Current ?? Settings,
      SaveSkipped = tag =>
      {
        Skipped.Add(tag);
        Settings = Settings with { SkippedUpdate = tag };
        return editor?.SetSkippedUpdate(tag) ?? SettingsUpdate.None;
      },
      Relaunch = relaunch ?? (arguments => Relaunches.Add(string.Join(' ', arguments))),
      Extract = extract,
    });
  }

  public ProcessEntry RunningEntry(string name) => new(1, name, Path.Combine(Rig.Root, name));

  public void AssertLeftoversGone()
  {
    Assert.False(Directory.Exists(Rig.Layout.DownloadDirectory));
    Assert.False(Directory.Exists(Rig.Layout.StagingDirectory));
  }
}
