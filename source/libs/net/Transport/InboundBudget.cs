using System;

namespace ECS3DNetTransport;

// A token bucket over the bytes one connection sends. It starts full and is used only by that connection's
// receive thread. The clock counts milliseconds.
internal sealed class InboundBudget(int connId, InboundLimits limits, Func<long> clock)
{
  // Added to each message's size, so a flood of tiny ones costs something. Mirrors
  // net::MessageQueue::messageOverheadBytes.
  public const int MessageOverheadBytes = 64;

  private double _available = limits.BurstBytes;
  private long _refilledAt = clock();

  public int ConnId => connId;
  public int BytesPerSecond => limits.BytesPerSecond;

  // False, charging nothing, when the bytes are more than what is left.
  public bool TryCharge(long bytes)
  {
    if (limits.BytesPerSecond == 0)
    {
      return true;
    }

    var now = clock();
    var refill = (now - _refilledAt) * (limits.BytesPerSecond / 1000.0);
    _available = Math.Min(limits.BurstBytes, _available + refill);
    _refilledAt = now;

    if (bytes > _available)
    {
      return false;
    }

    _available -= bytes;

    return true;
  }
}
