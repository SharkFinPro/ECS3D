using ECS3DNetTransport;
using Xunit;

namespace ECS3DManagedTests;

public sealed class InboundLimitsTests
{
  private const byte RolePlayer = 0;
  private const byte RoleEditor = 1;

  private long _now = 1000;

  private InboundBudget Budget(int bytesPerSecond, long burstBytes)
  {
    return new InboundBudget(7, new InboundLimits(1024, bytesPerSecond, burstBytes), () => _now);
  }

  [Fact]
  public void Budget_SpendsTheBurstThenRefillsAtTheRate()
  {
    var budget = Budget(1000, 3000);

    Assert.True(budget.TryCharge(3000));
    Assert.False(budget.TryCharge(1));

    _now += 500;
    Assert.False(budget.TryCharge(501));
    Assert.True(budget.TryCharge(500));
    Assert.False(budget.TryCharge(1));
  }

  [Fact]
  public void Budget_NeverHoldsMoreThanTheBurst()
  {
    var budget = Budget(1000, 3000);

    _now += 60_000;

    Assert.False(budget.TryCharge(3001));
    Assert.True(budget.TryCharge(3000));
  }

  [Fact]
  public void Budget_WithNoRateNeverRefuses()
  {
    var budget = Budget(0, 0);

    Assert.True(budget.TryCharge(int.MaxValue));
    Assert.True(budget.TryCharge(int.MaxValue));
  }

  [Theory]
  [InlineData(1024, 1000, 2000)]
  [InlineData(8192, 1000, 8256)]
  [InlineData(1024, 0, 0)]
  public void PlayerLimits_BurstCoversTwoSecondsAndOneWholeMessage(int maxMessageBytes, int bytesPerSecond,
    long burstBytes)
  {
    Assert.Equal(burstBytes, InboundLimits.Player(maxMessageBytes, bytesPerSecond).BurstBytes);
  }

  [Theory]
  [InlineData(true, RoleEditor, true)]
  [InlineData(true, RolePlayer, false)]
  [InlineData(false, RoleEditor, false)]
  [InlineData(false, RolePlayer, false)]
  public void LimitsFor_GivesTheEditorLimitsOnlyToAnEditServersEditor(bool editMode, byte role, bool editorLimits)
  {
    var backend = new TcpBackend { EditMode = editMode };

    Assert.Same(editorLimits ? backend.EditorLimits : backend.PlayerLimits, backend.LimitsFor(role));
  }

  [Fact]
  public void Defaults_HoldAPlayerFarBelowAnEditor()
  {
    var backend = new TcpBackend();

    Assert.Equal(64 * 1024, backend.PlayerLimits.MaxMessageBytes);
    Assert.Equal(2 * 1024 * 1024, backend.PlayerLimits.BytesPerSecond);
    Assert.Equal(64 * 1024 * 1024, backend.EditorLimits.MaxMessageBytes);
    Assert.Equal(0, backend.EditorLimits.BytesPerSecond);
  }
}
