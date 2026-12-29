using System;
using System.Collections.Generic;

namespace ScriptBridge;

public sealed class TimerHandle
{
    private readonly Scheduler? _owner;

    internal TimerHandle(Scheduler? owner, double due, double interval, bool repeating, Action action)
    {
        _owner = owner;
        Due = due;
        Interval = interval;
        Repeating = repeating;
        Action = action;
        isActive = owner != null;
    }

    public bool isActive { get; private set; }

    public void cancel()
    {
        if (!isActive)
        {
            return;
        }

        isActive = false;
        _owner?.Remove(this);
    }

    internal double Due { get; set; }

    internal double Interval { get; }

    internal bool Repeating { get; }

    internal Action Action { get; }

    internal void Deactivate() => isActive = false;
}

// Timers advance only through tick(dt), so they follow the simulation's fixed ticks: a paused or stopped
// scene freezes them, and a test can drive them deterministically.
internal sealed class Scheduler
{
    private readonly List<TimerHandle> _timers = new();
    private double _now;

    // Called when the first timer is added and when the last one goes.
    internal Action? ActivityChanged { get; set; }

    internal bool hasTimers => _timers.Count > 0;

    public TimerHandle after(float seconds, Action action)
    {
        if (action == null)
        {
            return Refuse(nameof(after), "null action");
        }

        if (!float.IsFinite(seconds) || seconds < 0f)
        {
            return Refuse(nameof(after), $"invalid duration {seconds}");
        }

        return Add(new TimerHandle(this, _now + seconds, 0.0, false, action));
    }

    public TimerHandle every(float seconds, Action action)
    {
        if (action == null)
        {
            return Refuse(nameof(every), "null action");
        }

        if (!float.IsFinite(seconds) || seconds <= 0f)
        {
            return Refuse(nameof(every), $"invalid duration {seconds}");
        }

        return Add(new TimerHandle(this, _now + seconds, seconds, true, action));
    }

    public void tick(float dt) => tick(dt, static _ => false);

    // isDropped says whether a callback's exception is dealt with, so the remaining timers still run.
    public void tick(float dt, Func<Exception, bool> isDropped)
    {
        if (!float.IsFinite(dt) || dt <= 0f)
        {
            return;
        }

        _now += dt;

        // A snapshot, so a callback may schedule or cancel timers; one scheduled mid-tick is not in it.
        foreach (var timer in _timers.ToArray())
        {
            if (!timer.isActive || timer.Due > _now)
            {
                continue;
            }

            // State is settled before the callback runs, so a throwing callback is not re-fired.
            if (timer.Repeating)
            {
                var missed = Math.Floor((_now - timer.Due) / timer.Interval) + 1.0;
                timer.Due += missed * timer.Interval;
            }
            else
            {
                timer.cancel();
            }

            try
            {
                timer.Action();
            }
            catch (Exception ex)
            {
                if (!isDropped(ex))
                {
                    throw;
                }
            }
        }
    }

    internal void Remove(TimerHandle timer)
    {
        if (_timers.Remove(timer) && _timers.Count == 0)
        {
            ActivityChanged?.Invoke();
        }
    }

    private TimerHandle Add(TimerHandle timer)
    {
        _timers.Add(timer);
        if (_timers.Count == 1)
        {
            ActivityChanged?.Invoke();
        }

        return timer;
    }

    private static TimerHandle Refuse(string method, string reason)
    {
        Log.warn($"{method}: {reason}; no timer scheduled");
        return new TimerHandle(null, 0.0, 0.0, false, static () => { });
    }
}
