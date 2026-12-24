using System.Collections.Generic;
using System.Threading;

namespace ECS3DNetTransport;

// One connection's outbound messages, in the order they were queued. A caller enqueues and the connection's
// own sender thread takes, so a peer that stops reading stalls only its sender thread.
internal sealed class SendQueue(long maxQueuedBytes)
{
  // How many droppable messages may wait; queuing one more removes the oldest.
  internal const int MaxQueuedDroppable = 8;

  private readonly record struct Entry(byte[] Message, bool Droppable);

  private readonly object _lock = new();
  private readonly LinkedList<Entry> _messages = new();
  // The droppable entries of _messages, oldest first.
  private readonly Queue<LinkedListNode<Entry>> _droppable = new();
  // Bytes of the messages that cannot be dropped.
  private long _queuedBytes;
  // Whether the message last taken cannot be dropped and may still be on its way out.
  private bool _sendingUndroppable;
  private bool _lostMessages;
  private bool _completed;
  private bool _closed;

  public long MaxQueuedBytes => maxQueuedBytes;

  // True once a message that cannot be dropped was discarded unsent or abandoned while being sent.
  public bool LostMessages
  {
    get
    {
      lock (_lock)
      {
        return _lostMessages;
      }
    }
  }

  public bool TryEnqueue(byte[] message)
  {
    return TryEnqueue(message, droppable: false);
  }

  // False when the queue is already backed up past the cap, which tells the caller to drop the peer. A queue
  // holding nothing undroppable accepts any one message, so a single maximum-size snapshot is never refused.
  // A droppable message is never refused. A completed or closed queue accepts and discards: the connection
  // is already going away and its own teardown reports that.
  public bool TryEnqueue(byte[] message, bool droppable)
  {
    lock (_lock)
    {
      if (_closed || _completed)
      {
        return true;
      }

      if (!droppable)
      {
        if (_queuedBytes != 0 && _queuedBytes + message.Length > maxQueuedBytes)
        {
          return false;
        }

        _queuedBytes += message.Length;
      }

      var node = _messages.AddLast(new Entry(message, droppable));
      if (droppable)
      {
        _droppable.Enqueue(node);
        if (_droppable.Count > MaxQueuedDroppable)
        {
          _messages.Remove(_droppable.Dequeue());
        }
      }

      Monitor.Pulse(_lock);

      return true;
    }
  }

  // Queues a message that only matters while nothing else is waiting, as anything already queued serves its
  // purpose. It counts as droppable.
  public void EnqueueIfIdle(byte[] message)
  {
    lock (_lock)
    {
      if (_messages.Count == 0)
      {
        TryEnqueue(message, droppable: true);
      }
    }
  }

  // Blocks until a message is available. Null once the queue is closed, even with messages left, or once a
  // completed queue has been emptied.
  public byte[]? Take()
  {
    lock (_lock)
    {
      // Asking for the next message means the last one was sent.
      _sendingUndroppable = false;

      while (!_closed && !_completed && _messages.Count == 0)
      {
        Monitor.Wait(_lock);
      }

      if (_closed || _messages.Count == 0)
      {
        return null;
      }

      var entry = _messages.First!.Value;
      _messages.RemoveFirst();

      if (entry.Droppable)
      {
        _droppable.Dequeue();
      }
      else
      {
        _queuedBytes -= entry.Message.Length;
        _sendingUndroppable = true;
      }

      return entry.Message;
    }
  }

  // Accepts nothing more; what is already queued is still handed out.
  public void Complete()
  {
    lock (_lock)
    {
      _completed = true;
      Monitor.PulseAll(_lock);
    }
  }

  // Close, for when the message last taken did not get through either.
  public void Abandon()
  {
    lock (_lock)
    {
      _lostMessages |= _sendingUndroppable;
      Close();
    }
  }

  // Discards what is queued.
  public void Close()
  {
    lock (_lock)
    {
      _lostMessages |= _queuedBytes != 0;
      _closed = true;
      _messages.Clear();
      _droppable.Clear();
      _queuedBytes = 0;
      Monitor.PulseAll(_lock);
    }
  }
}
