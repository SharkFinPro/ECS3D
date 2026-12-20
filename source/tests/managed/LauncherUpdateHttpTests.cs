using System;
using System.IO;
using System.Net;
using System.Net.Http;
using System.Text;
using System.Threading;
using System.Threading.Tasks;
using ECS3DLauncher.Services;
using Xunit;

namespace ECS3DManagedTests;

public class LauncherUpdateHttpTests
{
  private static readonly Uri Address = new("https://api.github.com/repos/x/y/releases");

  private sealed class StubHandler(Func<HttpRequestMessage, CancellationToken, Task<HttpResponseMessage>> respond) : HttpMessageHandler
  {
    public HttpRequestMessage? Last { get; private set; }

    protected override Task<HttpResponseMessage> SendAsync(HttpRequestMessage request, CancellationToken cancellationToken)
    {
      Last = request;
      cancellationToken.ThrowIfCancellationRequested();
      return respond(request, cancellationToken);
    }
  }

  private static HttpResponseMessage Ok(string body) => new(HttpStatusCode.OK) { Content = new StringContent(body, Encoding.UTF8) };

  private static StubHandler Handler(Func<HttpRequestMessage, HttpResponseMessage> respond) =>
    new((request, _) => Task.FromResult(respond(request)));

  private static StubHandler Stalled() =>
    new(async (_, token) =>
    {
      await Task.Delay(Timeout.Infinite, token);
      return Ok("");
    });

  private static HttpUpdateClient Impatient(HttpMessageHandler handler) =>
    new(handler, "0.1.0", TimeSpan.FromMilliseconds(50));

  [Fact]
  public async Task GetStringAsync_sends_the_user_agent_and_accept_headers()
  {
    var handler = Handler(_ => Ok("[]"));
    using var client = new HttpUpdateClient(handler);
    Assert.Equal("[]", await client.GetStringAsync(Address, CancellationToken.None));
    Assert.Contains("ECS3DLauncher/", handler.Last!.Headers.UserAgent.ToString());
    Assert.Equal("application/vnd.github+json", handler.Last.Headers.Accept.ToString());
  }

  [Theory]
  [InlineData("0.1.0 beta", "ECS3DLauncher/0.1.0-beta")]
  [InlineData("0.1.0+nightly.1", "ECS3DLauncher/0.1.0+nightly.1")]
  [InlineData("", "ECS3DLauncher/dev")]
  public async Task Requests_survive_a_version_that_is_not_a_header_token(string version, string expected)
  {
    var handler = Handler(_ => Ok("[]"));
    using var client = new HttpUpdateClient(handler, version, TimeSpan.FromSeconds(5));
    await client.GetStringAsync(Address, CancellationToken.None);
    Assert.Equal(expected, handler.Last!.Headers.UserAgent.ToString());
  }

  [Fact]
  public async Task GetStringAsync_turns_a_404_into_a_feed_exception()
  {
    using var client = new HttpUpdateClient(Handler(_ => new HttpResponseMessage(HttpStatusCode.NotFound)));
    var error = await Assert.ThrowsAsync<UpdateFeedException>(() => client.GetStringAsync(Address, CancellationToken.None));
    Assert.Contains("404", error.Message);
  }

  [Fact]
  public async Task GetStringAsync_turns_a_network_failure_into_a_feed_exception()
  {
    using var client = new HttpUpdateClient(Handler(_ => throw new HttpRequestException("no route")));
    var error = await Assert.ThrowsAsync<UpdateFeedException>(() => client.GetStringAsync(Address, CancellationToken.None));
    Assert.Contains("no route", error.Message);
  }

  [Fact]
  public async Task GetStringAsync_turns_a_body_cut_off_mid_read_into_a_feed_exception()
  {
    using var client = new HttpUpdateClient(Handler(_ => new HttpResponseMessage(HttpStatusCode.OK) { Content = new StreamContent(new CutOffStream()) }));
    var error = await Assert.ThrowsAsync<UpdateFeedException>(() => client.GetStringAsync(Address, CancellationToken.None));
    Assert.Contains("ended prematurely", error.Message);
  }

  private sealed class CutOffStream : Stream
  {
    public override bool CanRead => true;

    public override bool CanSeek => false;

    public override bool CanWrite => false;

    public override long Length => throw new NotSupportedException();

    public override long Position
    {
      get => throw new NotSupportedException();
      set => throw new NotSupportedException();
    }

    public override int Read(byte[] buffer, int offset, int count) => throw new IOException("the response ended prematurely");

    public override ValueTask<int> ReadAsync(Memory<byte> buffer, CancellationToken cancellationToken = default) =>
      throw new IOException("the response ended prematurely");

    public override void Flush()
    {
    }

    public override long Seek(long offset, SeekOrigin origin) => throw new NotSupportedException();

    public override void SetLength(long value) => throw new NotSupportedException();

    public override void Write(byte[] buffer, int offset, int count) => throw new NotSupportedException();
  }
  [Fact]
  public async Task GetStringAsync_turns_a_stalled_server_into_a_feed_exception()
  {
    using var client = Impatient(Stalled());
    var error = await Assert.ThrowsAsync<UpdateFeedException>(() => client.GetStringAsync(Address, CancellationToken.None));
    Assert.Contains("did not answer", error.Message);
  }

  [Fact]
  public async Task GetStringAsync_lets_a_pre_cancelled_token_through()
  {
    using var client = new HttpUpdateClient(Handler(_ => Ok("[]")));
    using var cancelled = new CancellationTokenSource();
    await cancelled.CancelAsync();
    await Assert.ThrowsAnyAsync<OperationCanceledException>(() => client.GetStringAsync(Address, cancelled.Token));
  }

  [Fact]
  public async Task GetStringAsync_lets_a_mid_flight_cancellation_through()
  {
    using var client = new HttpUpdateClient(Stalled());
    using var source = new CancellationTokenSource();
    var pending = client.GetStringAsync(Address, source.Token);
    await source.CancelAsync();
    var error = await Assert.ThrowsAnyAsync<OperationCanceledException>(() => pending);
    Assert.IsNotType<UpdateFeedException>(error);
  }

  [Fact]
  public async Task GetStringAsync_accepts_a_body_at_the_limit_and_rejects_one_past_it()
  {
    var atLimit = new string('a', HttpUpdateClient.MaxStringBytes);
    using var fits = new HttpUpdateClient(Handler(_ => Ok(atLimit)));
    Assert.Equal(atLimit.Length, (await fits.GetStringAsync(Address, CancellationToken.None)).Length);

    using var tooBig = new HttpUpdateClient(Handler(_ => Ok(atLimit + "a")));
    var error = await Assert.ThrowsAsync<UpdateFeedException>(() => tooBig.GetStringAsync(Address, CancellationToken.None));
    Assert.Contains("more than 4 MiB", error.Message);
  }

  [Fact]
  public async Task OpenReadAsync_returns_the_body()
  {
    var handler = Handler(_ => Ok("payload"));
    using var client = new HttpUpdateClient(handler);
    await using var stream = await client.OpenReadAsync(Address, CancellationToken.None);
    using var reader = new StreamReader(stream);
    Assert.Equal("payload", await reader.ReadToEndAsync());
    Assert.Contains("ECS3DLauncher/", handler.Last!.Headers.UserAgent.ToString());
  }

  [Fact]
  public async Task OpenReadAsync_turns_a_failed_status_into_a_feed_exception()
  {
    using var client = new HttpUpdateClient(Handler(_ => new HttpResponseMessage(HttpStatusCode.InternalServerError)));
    await Assert.ThrowsAsync<UpdateFeedException>(() => client.OpenReadAsync(Address, CancellationToken.None));
  }

  [Fact]
  public async Task OpenReadAsync_turns_a_network_failure_into_a_feed_exception()
  {
    using var client = new HttpUpdateClient(Handler(_ => throw new HttpRequestException("reset")));
    await Assert.ThrowsAsync<UpdateFeedException>(() => client.OpenReadAsync(Address, CancellationToken.None));
  }

  [Fact]
  public async Task OpenReadAsync_turns_a_server_that_never_sends_headers_into_a_feed_exception()
  {
    using var client = Impatient(Stalled());
    var error = await Assert.ThrowsAsync<UpdateFeedException>(() => client.OpenReadAsync(Address, CancellationToken.None));
    Assert.Contains("did not answer", error.Message);
  }

  [Fact]
  public async Task OpenReadAsync_does_not_time_out_the_body()
  {
    var handler = Handler(_ => new HttpResponseMessage(HttpStatusCode.OK) { Content = new StreamContent(new SlowStream()) });
    using var client = Impatient(handler);
    await using var stream = await client.OpenReadAsync(Address, CancellationToken.None);
    var buffer = new byte[4];
    Assert.Equal(4, await stream.ReadAsync(buffer));
  }

  [Fact]
  public async Task OpenReadAsync_lets_a_pre_cancelled_token_through()
  {
    using var client = new HttpUpdateClient(Handler(_ => Ok("x")));
    using var cancelled = new CancellationTokenSource();
    await cancelled.CancelAsync();
    await Assert.ThrowsAnyAsync<OperationCanceledException>(() => client.OpenReadAsync(Address, cancelled.Token));
  }

  [Fact]
  public async Task OpenReadAsync_lets_a_mid_flight_cancellation_through()
  {
    using var client = new HttpUpdateClient(Stalled());
    using var source = new CancellationTokenSource();
    var pending = client.OpenReadAsync(Address, source.Token);
    await source.CancelAsync();
    var error = await Assert.ThrowsAnyAsync<OperationCanceledException>(() => pending);
    Assert.IsNotType<UpdateFeedException>(error);
  }

  private sealed class SlowStream : Stream
  {
    public override bool CanRead => true;

    public override bool CanSeek => false;

    public override bool CanWrite => false;

    public override long Length => throw new NotSupportedException();

    public override long Position
    {
      get => throw new NotSupportedException();
      set => throw new NotSupportedException();
    }

    public override int Read(byte[] buffer, int offset, int count) => throw new NotSupportedException();

    public override async ValueTask<int> ReadAsync(Memory<byte> buffer, CancellationToken cancellationToken = default)
    {
      await Task.Delay(200, cancellationToken);
      buffer.Span[..4].Fill(1);
      return 4;
    }

    public override void Flush()
    {
    }

    public override long Seek(long offset, SeekOrigin origin) => throw new NotSupportedException();

    public override void SetLength(long value) => throw new NotSupportedException();

    public override void Write(byte[] buffer, int offset, int count) => throw new NotSupportedException();
  }
}