using System;
using System.IO;
using System.Threading;
using System.Threading.Tasks;

namespace ECS3DLauncher.Services;

// Both members throw UpdateFeedException for HTTP, network, size-limit and timeout failures; the caller's cancellation propagates.
public interface IUpdateHttp
{
    Task<string> GetStringAsync(Uri uri, CancellationToken cancellationToken);

    Task<Stream> OpenReadAsync(Uri uri, CancellationToken cancellationToken);
}