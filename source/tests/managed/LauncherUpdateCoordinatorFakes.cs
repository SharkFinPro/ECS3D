using System;
using System.Collections.Generic;
using System.IO;
using System.Threading;
using System.Threading.Tasks;
using ECS3DLauncher.Services;

namespace ECS3DManagedTests;

internal sealed class ArchiveHttp : IUpdateHttp
{
  private readonly Dictionary<string, byte[]> _archives = [];

  public List<string> Requests { get; } = [];

  public Action? OnRead { get; set; }

  public void Serve(Uri url, byte[] bytes) => _archives[url.ToString()] = bytes;

  public Task<string> GetStringAsync(Uri uri, CancellationToken cancellationToken) =>
    throw new UpdateFeedException("not served: " + uri);

  public Task<Stream> OpenReadAsync(Uri uri, CancellationToken cancellationToken)
  {
    Requests.Add(uri.ToString());
    return Task.FromResult<Stream>(new HookedStream(_archives[uri.ToString()], () => OnRead?.Invoke()));
  }

  private sealed class HookedStream(byte[] bytes, Action onRead) : MemoryStream(bytes)
  {
    public override ValueTask<int> ReadAsync(Memory<byte> buffer, CancellationToken cancellationToken = default)
    {
      onRead();
      return base.ReadAsync(buffer, cancellationToken);
    }
  }
}

internal sealed class ScriptedProcessList(Func<int, ProcessEntry[]> entries) : IProcessList
{
  public int Calls { get; private set; }

  public IReadOnlyList<ProcessEntry> Snapshot() => entries(Calls++);
}

internal sealed class SyncProgress<T>(Action<T> report) : IProgress<T>
{
  public void Report(T value) => report(value);
}

// A feed whose answer waits until the test releases it.
internal sealed class BlockingUpdateFeed(FeedRelease? latest) : IUpdateFeed
{
  private TaskCompletionSource _release = new();

  public int LatestCalls { get; private set; }

  public UpdateChannel Channel => UpdateChannel.Nightly;

  public void Release() => _release.TrySetResult();

  // Makes the next answers wait for another Release.
  public void Hold() => _release = new TaskCompletionSource();

  public async Task<FeedRelease?> LatestAsync(CancellationToken cancellationToken)
  {
    LatestCalls++;
    await _release.Task;
    return latest;
  }

  public bool IsNewer(string candidateTag, string installedTag) =>
    string.CompareOrdinal(candidateTag, installedTag) > 0;
}
