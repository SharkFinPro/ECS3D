using System;
using System.Collections.Generic;
using System.Linq;

namespace ECS3DLauncher.Services;

// Decides when the launcher closes for an editor that opened: not while another launch is still being watched, as
// its failure would go unreported. Only the end of a watch looks again. Use from one thread.
public sealed class EditorCloseGate
{
    private readonly Func<bool> _mayClose;
    private readonly Action _close;
    private readonly HashSet<IRunningProcess> _watching = [];
    private IRunningProcess? _waiting;

    public EditorCloseGate(Func<bool> mayClose, Action close)
    {
        _mayClose = mayClose;
        _close = close;
    }

    public void WatchStarted(IRunningProcess process) => _watching.Add(process);

    public void WatchEnded(IRunningProcess process)
    {
        _watching.Remove(process);
        if (_waiting is { } editor)
        {
            Opened(editor);
        }
    }

    public void Opened(IRunningProcess editor)
    {
        _waiting = null;
        if (!_mayClose())
        {
            return;
        }

        if (_watching.Any(other => !ReferenceEquals(other, editor)))
        {
            _waiting = editor;
            return;
        }

        _close();
    }
}
