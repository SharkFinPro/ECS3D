using System;
using System.Collections.Generic;
using System.IO;
using System.Text;
using System.Threading;
using System.Threading.Tasks;
using ECS3DLauncher.Services;

namespace ECS3DManagedTests;

internal sealed class FakeUpdateHttp : IUpdateHttp
{
  private readonly Dictionary<string, string> _texts = [];
  private readonly Dictionary<string, Exception> _failures = [];

  public List<string> Requests { get; } = [];

  public void Respond(string url, string text) => _texts[url] = text;

  public void Fail(string url, Exception failure) => _failures[url] = failure;

  public Task<string> GetStringAsync(Uri uri, CancellationToken cancellationToken)
  {
    cancellationToken.ThrowIfCancellationRequested();
    Requests.Add(uri.ToString());
    if (_failures.TryGetValue(uri.ToString(), out var failure))
    {
      throw failure;
    }

    return _texts.TryGetValue(uri.ToString(), out var text)
      ? Task.FromResult(text)
      : throw new UpdateFeedException("not found: " + uri);
  }

  public Task<Stream> OpenReadAsync(Uri uri, CancellationToken cancellationToken)
  {
    Requests.Add(uri.ToString());
    return Task.FromResult<Stream>(new MemoryStream(Encoding.UTF8.GetBytes(_texts.GetValueOrDefault(uri.ToString(), ""))));
  }
}

internal static class ManifestSamples
{
  public const string Sha = "ABCDEF0123456789abcdef0123456789ABCDEF0123456789abcdef0123456789";

  public const string Commit = "0123456789abcdef0123456789abcdef01234567";

  public const string Tag = "nightly-20261219.26";

  public static string Json(string tag = Tag, string channel = "nightly") => """
    {"schema":1,"channel":"@CHANNEL@","version":"0.1.0+@TAG@","tag":"@TAG@","commit":"@COMMIT@",
     "published":"2026-12-19T05:47:10Z","platforms":{
      "linux-x64":{"file":"ECS3D-@TAG@-linux-x64.tar.gz","url":"https://github.com/SharkFinPro/ECS3D/releases/download/@TAG@/ECS3D-@TAG@-linux-x64.tar.gz","sha256":"@SHA@","size":34694924},
      "windows-x64":{"file":"ECS3D-@TAG@-windows-x64.zip","url":"https://github.com/SharkFinPro/ECS3D/releases/download/@TAG@/ECS3D-@TAG@-windows-x64.zip","sha256":"@SHA@","size":40000000}}}
    """
    .Replace("@CHANNEL@", channel).Replace("@TAG@", tag).Replace("@COMMIT@", Commit).Replace("@SHA@", Sha);

  public static ReleaseManifest Manifest(string tag = Tag) => ReleaseManifestParser.Parse(Json(tag));
}