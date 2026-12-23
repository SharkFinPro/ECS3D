using System;

namespace ECS3DNetTransport;

// What one connection may send after its handshake. A BytesPerSecond of 0 means no rate limit, and
// BurstBytes is then unused.
internal sealed record InboundLimits(int MaxMessageBytes, int BytesPerSecond, long BurstBytes)
{
  // Mirrors net::PlayerLimits (PlayerLimits.h), which a server passes in through serverSetPlayerLimits.
  public const int DefaultPlayerMaxMessageBytes = 64 * 1024;
  public const int DefaultPlayerBytesPerSecond = 2 * 1024 * 1024;

  // The burst absorbs what a stalled link delivers at once, and always fits one maximum-size message.
  public static InboundLimits Player(int maxMessageBytes, int bytesPerSecond)
  {
    var burst = bytesPerSecond > 0
      ? Math.Max(2L * bytesPerSecond, (long)maxMessageBytes + InboundBudget.MessageOverheadBytes)
      : 0;

    return new InboundLimits(maxMessageBytes, Math.Max(bytesPerSecond, 0), burst);
  }

  public static InboundLimits Editor(int maxMessageBytes)
  {
    return new InboundLimits(maxMessageBytes, 0, 0);
  }
}
