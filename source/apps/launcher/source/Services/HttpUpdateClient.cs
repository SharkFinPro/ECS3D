using System;
using System.IO;
using System.Net.Http;
using System.Net.Http.Headers;
using System.Text;
using System.Threading;
using System.Threading.Tasks;

namespace ECS3DLauncher.Services;

public sealed class HttpUpdateClient : IUpdateHttp, IDisposable
{
    internal const int MaxStringBytes = 4 * 1024 * 1024;

    private static readonly TimeSpan DefaultWait = TimeSpan.FromSeconds(30);

    private readonly HttpClient _client;
    private readonly string _version;
    private readonly TimeSpan _wait;

    public HttpUpdateClient()
        : this(new HttpClientHandler())
    {
    }

    public HttpUpdateClient(HttpMessageHandler handler)
        : this(handler, AppVersion.Current(), DefaultWait)
    {
    }

    internal HttpUpdateClient(HttpMessageHandler handler, string version, TimeSpan wait)
    {
        // Downloads can take minutes, so the client has no overall timeout; each request bounds its own wait.
        _client = new HttpClient(handler) { Timeout = Timeout.InfiniteTimeSpan };
        _version = SanitizeVersion(version);
        _wait = wait;
    }

    public async Task<string> GetStringAsync(Uri uri, CancellationToken cancellationToken)
    {
        using var timeout = CancellationTokenSource.CreateLinkedTokenSource(cancellationToken);
        timeout.CancelAfter(_wait);
        try
        {
            using var request = CreateRequest(uri);
            request.Headers.Accept.Add(new MediaTypeWithQualityHeaderValue("application/vnd.github+json"));
            using var response = await _client.SendAsync(request, HttpCompletionOption.ResponseHeadersRead, timeout.Token)
                .ConfigureAwait(false);
            EnsureSuccess(response, uri);
            return await ReadBoundedAsync(response, uri, timeout.Token).ConfigureAwait(false);
        }
        catch (OperationCanceledException) when (!cancellationToken.IsCancellationRequested)
        {
            throw TimedOut(uri);
        }
        catch (Exception ex) when (ex is HttpRequestException or IOException)
        {
            throw Unreachable(uri, ex);
        }
    }

    public async Task<Stream> OpenReadAsync(Uri uri, CancellationToken cancellationToken)
    {
        try
        {
            using var request = CreateRequest(uri);
            var response = await SendForHeadersAsync(request, cancellationToken).ConfigureAwait(false);
            try
            {
                EnsureSuccess(response, uri);
                var body = await response.Content.ReadAsStreamAsync(cancellationToken).ConfigureAwait(false);
                return new ResponseStream(body, response);
            }
            catch
            {
                response.Dispose();
                throw;
            }
        }
        catch (OperationCanceledException) when (!cancellationToken.IsCancellationRequested)
        {
            throw TimedOut(uri);
        }
        catch (Exception ex) when (ex is HttpRequestException or IOException)
        {
            throw Unreachable(uri, ex);
        }
    }

    public void Dispose() => _client.Dispose();

    // The wait applies to the response headers only; the body then streams for as long as the caller allows.
    private async Task<HttpResponseMessage> SendForHeadersAsync(HttpRequestMessage request, CancellationToken cancellationToken)
    {
        using var timeout = CancellationTokenSource.CreateLinkedTokenSource(cancellationToken);
        timeout.CancelAfter(_wait);
        return await _client.SendAsync(request, HttpCompletionOption.ResponseHeadersRead, timeout.Token).ConfigureAwait(false);
    }

    internal static string SanitizeVersion(string version)
    {
        var builder = new StringBuilder();
        foreach (var c in version)
        {
            builder.Append(char.IsAsciiLetterOrDigit(c) || "!#$%&'*+-.^_`|~".Contains(c) ? c : '-');
        }

        return builder.Length == 0 ? AppVersion.Fallback : builder.ToString();
    }

    private static async Task<string> ReadBoundedAsync(HttpResponseMessage response, Uri uri, CancellationToken cancellationToken)
    {
        await using var body = await response.Content.ReadAsStreamAsync(cancellationToken).ConfigureAwait(false);
        using var buffer = new MemoryStream();
        var chunk = new byte[16 * 1024];
        int read;
        while ((read = await body.ReadAsync(chunk, cancellationToken).ConfigureAwait(false)) > 0)
        {
            buffer.Write(chunk, 0, read);
            if (buffer.Length > MaxStringBytes)
            {
                throw new UpdateFeedException($"{uri} answered with more than {MaxStringBytes / (1024 * 1024)} MiB of text.");
            }
        }

        return Encoding.UTF8.GetString(buffer.GetBuffer(), 0, (int)buffer.Length);
    }

    private HttpRequestMessage CreateRequest(Uri uri)
    {
        var request = new HttpRequestMessage(HttpMethod.Get, uri);
        request.Headers.UserAgent.Add(new ProductInfoHeaderValue("ECS3DLauncher", _version));
        return request;
    }

    private UpdateFeedException TimedOut(Uri uri) =>
        new($"{uri} did not answer within {_wait.TotalSeconds:0.###} seconds.");

    private static UpdateFeedException Unreachable(Uri uri, Exception inner) =>
        new($"{uri} could not be reached: {inner.Message}", inner);

    private static void EnsureSuccess(HttpResponseMessage response, Uri uri)
    {
        if (!response.IsSuccessStatusCode)
        {
            throw new UpdateFeedException($"{uri} answered {(int)response.StatusCode} {response.ReasonPhrase}.");
        }
    }

    // Disposing the stream also releases the response that owns the connection.
    private sealed class ResponseStream(Stream inner, HttpResponseMessage response) : Stream
    {
        public override bool CanRead => inner.CanRead;

        public override bool CanSeek => false;

        public override bool CanWrite => false;

        public override long Length => throw new NotSupportedException();

        public override long Position
        {
            get => throw new NotSupportedException();
            set => throw new NotSupportedException();
        }

        public override int Read(byte[] buffer, int offset, int count) => inner.Read(buffer, offset, count);

        public override int Read(Span<byte> buffer) => inner.Read(buffer);

        public override ValueTask<int> ReadAsync(Memory<byte> buffer, CancellationToken cancellationToken = default) =>
            inner.ReadAsync(buffer, cancellationToken);

        public override Task<int> ReadAsync(byte[] buffer, int offset, int count, CancellationToken cancellationToken) =>
            inner.ReadAsync(buffer, offset, count, cancellationToken);

        public override void Flush()
        {
        }

        public override long Seek(long offset, SeekOrigin origin) => throw new NotSupportedException();

        public override void SetLength(long value) => throw new NotSupportedException();

        public override void Write(byte[] buffer, int offset, int count) => throw new NotSupportedException();

        protected override void Dispose(bool disposing)
        {
            if (disposing)
            {
                inner.Dispose();
                response.Dispose();
            }

            base.Dispose(disposing);
        }
    }
}