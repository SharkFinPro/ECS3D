using System;
using System.Collections.Generic;
using System.Linq;
using System.Threading.Tasks;
using ECS3DNetTransport;
using Xunit;

namespace ECS3DManagedTests;

public sealed class SendQueueTests
{
  private const int WaitMs = 5000;

  private static byte[] Message(int length, byte fill = 0)
  {
    var message = new byte[length];
    Array.Fill(message, fill);
    return message;
  }

  [Fact]
  public void Take_ReturnsMessagesInTheOrderTheyWereQueued()
  {
    var queue = new SendQueue(1024);
    var first = Message(4, 1);
    var second = Message(4, 2);
    var third = Message(4, 3);

    Assert.True(queue.TryEnqueue(first));
    Assert.True(queue.TryEnqueue(second));
    Assert.True(queue.TryEnqueue(third));

    Assert.Same(first, queue.Take());
    Assert.Same(second, queue.Take());
    Assert.Same(third, queue.Take());
  }

  [Fact]
  public void EmptyQueue_AcceptsOneMessageLargerThanTheCap()
  {
    var queue = new SendQueue(10);
    var big = Message(100);

    Assert.True(queue.TryEnqueue(big));
    Assert.Same(big, queue.Take());
  }

  [Fact]
  public void NonEmptyQueue_RefusesAMessageOverTheCap_AndAcceptsOneOnceATakeFreedRoom()
  {
    var queue = new SendQueue(10);

    Assert.True(queue.TryEnqueue(Message(6)));
    Assert.False(queue.TryEnqueue(Message(6)));
    Assert.True(queue.TryEnqueue(Message(4)));

    Assert.NotNull(queue.Take());

    Assert.True(queue.TryEnqueue(Message(6)));
  }

  [Fact]
  public void Take_BlocksUntilAnotherThreadEnqueues()
  {
    var queue = new SendQueue(1024);
    var message = Message(3, 9);

    var taker = Task.Run(queue.Take);
    Assert.False(taker.Wait(200), "Take returned before anything was queued.");

    Assert.True(queue.TryEnqueue(message));

    Assert.True(taker.Wait(WaitMs), "Take did not wake for the enqueued message.");
    Assert.Same(message, taker.Result);
  }

  [Fact]
  public void Close_WakesABlockedTakeWithNull()
  {
    var queue = new SendQueue(1024);

    var taker = Task.Run(queue.Take);
    Assert.False(taker.Wait(200), "Take returned before the queue was closed.");

    queue.Close();

    Assert.True(taker.Wait(WaitMs), "Take did not wake when the queue closed.");
    Assert.Null(taker.Result);
  }

  [Fact]
  public void Close_DiscardsQueuedMessages_AndIsIdempotent()
  {
    var queue = new SendQueue(1024);
    Assert.True(queue.TryEnqueue(Message(4)));

    queue.Close();
    queue.Close();

    Assert.Null(queue.Take());
  }

  [Fact]
  public void PastTheDroppableLimit_OnlyTheOldestDroppableMessagesAreRemoved()
  {
    var queue = new SendQueue(1024);
    var expected = new List<byte[]>();

    for (var i = 0; i < SendQueue.MaxQueuedDroppable + 2; ++i)
    {
      var kept = Message(2);
      var droppable = Message(2);
      Assert.True(queue.TryEnqueue(droppable, droppable: true));
      Assert.True(queue.TryEnqueue(kept));

      if (i >= 2)
      {
        expected.Add(droppable);
      }

      expected.Add(kept);
    }

    queue.Complete();

    var taken = new List<byte[]>();
    while (queue.Take() is { } message)
    {
      taken.Add(message);
    }

    Assert.Equal(expected.Count, taken.Count);
    Assert.All(expected.Zip(taken), pair => Assert.Same(pair.First, pair.Second));
  }

  [Fact]
  public void TakingADroppableMessage_MakesRoomForAnotherOne()
  {
    var queue = new SendQueue(1024);
    var messages = Enumerable.Range(0, SendQueue.MaxQueuedDroppable + 1).Select(_ => Message(1)).ToArray();

    foreach (var message in messages.Take(SendQueue.MaxQueuedDroppable))
    {
      queue.TryEnqueue(message, droppable: true);
    }

    Assert.Same(messages[0], queue.Take());
    queue.TryEnqueue(messages[^1], droppable: true);

    Assert.All(messages.Skip(1), message => Assert.Same(message, queue.Take()));
  }

  [Fact]
  public void DroppableMessages_AreNeverRefusedAndDoNotCountAgainstTheCap()
  {
    var queue = new SendQueue(10);

    Assert.True(queue.TryEnqueue(Message(8)));
    Assert.True(queue.TryEnqueue(Message(100), droppable: true));
    Assert.True(queue.TryEnqueue(Message(2)));
    Assert.False(queue.TryEnqueue(Message(1)));
  }

  [Fact]
  public void Complete_HandsOutWhatWasQueuedAndAcceptsNothingMore()
  {
    var queue = new SendQueue(1024);
    var queued = Message(4, 1);
    Assert.True(queue.TryEnqueue(queued));

    queue.Complete();
    Assert.True(queue.TryEnqueue(Message(4, 2)));

    Assert.Same(queued, queue.Take());
    Assert.Null(queue.Take());
  }

  [Theory]
  [InlineData(false)]
  [InlineData(true)]
  public void ClosingOrAbandoning_CountsAsALossOnlyForMessagesThatCannotBeDropped(bool droppable)
  {
    var queued = new SendQueue(1024);
    queued.TryEnqueue(Message(4), droppable);
    queued.Close();

    var inFlight = new SendQueue(1024);
    inFlight.TryEnqueue(Message(4), droppable);
    inFlight.Take();
    inFlight.Abandon();

    Assert.Equal(!droppable, queued.LostMessages);
    Assert.Equal(!droppable, inFlight.LostMessages);
  }

  [Fact]
  public void AbandoningAfterEverythingWasSent_LosesNothing()
  {
    var queue = new SendQueue(1024);
    queue.TryEnqueue(Message(4));
    queue.Complete();

    Assert.NotNull(queue.Take());
    Assert.Null(queue.Take());
    queue.Abandon();

    Assert.False(queue.LostMessages);
  }

  [Fact]
  public void EnqueueIfIdle_QueuesOnlyWhenNothingWaitsAndIsNeverALoss()
  {
    var queue = new SendQueue(1024);
    queue.TryEnqueue(Message(4));
    queue.EnqueueIfIdle(Message(1));

    Assert.Equal(4, queue.Take()!.Length);

    queue.EnqueueIfIdle(Message(1));
    queue.EnqueueIfIdle(Message(2));
    Assert.Single(queue.Take()!);

    queue.EnqueueIfIdle(Message(1));
    queue.Complete();
    queue.EnqueueIfIdle(Message(1));
    Assert.NotNull(queue.Take());
    Assert.Null(queue.Take());

    queue.Abandon();
    Assert.False(queue.LostMessages);
  }

  [Fact]
  public void EnqueueAfterClose_ReportsSuccessAndDropsTheMessage()
  {
    var queue = new SendQueue(1);
    queue.Close();

    Assert.True(queue.TryEnqueue(Message(100)));
    Assert.True(queue.TryEnqueue(Message(100)));
    Assert.Null(queue.Take());
  }
}
