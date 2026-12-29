using System;
using System.Collections.Generic;
using System.Runtime.CompilerServices;

namespace ScriptBridge;

// Decides whether a script that threw keeps running, and reports it without flooding the log. Both tables
// hold their keys weakly, so a detached instance drops its bookkeeping and a reloaded assembly can unload.
internal sealed class ExceptionContinuation
{
    internal static readonly TimeSpan ReportInterval = TimeSpan.FromSeconds(5);

    private sealed class Report
    {
        public long Timestamp;
        public int Dropped;
    }

    private readonly ConditionalWeakTable<Type, object> _optedIn = new();
    private readonly ConditionalWeakTable<ScriptInstance, Dictionary<string, Report>> _reports = new();

    internal TimeProvider Clock { get; set; } = TimeProvider.System;

    // False leaves the exception to the caller, which stops the script.
    internal bool TryContinue(ScriptInstance instance, string uuid, string className, string methodName,
                              Exception ex)
    {
        var optedIn = (bool)_optedIn.GetValue(instance.GetType(),
            static type => type.IsDefined(typeof(ContinueAfterExceptionAttribute), inherit: true));
        if (!optedIn)
        {
            return false;
        }

        var now = Clock.GetTimestamp();
        var reports = _reports.GetOrCreateValue(instance);
        if (!reports.TryGetValue(methodName, out var report))
        {
            reports[methodName] = new Report { Timestamp = now };
            Write(uuid, className, methodName, 0, ex);
        }
        else if (Clock.GetElapsedTime(report.Timestamp, now) >= ReportInterval)
        {
            Write(uuid, className, methodName, report.Dropped, ex);
            report.Timestamp = now;
            report.Dropped = 0;
        }
        else
        {
            report.Dropped++;
        }

        return true;
    }

    private static void Write(string uuid, string className, string methodName, int dropped, Exception ex)
    {
        var message = $"Script '{className}' on object {uuid} threw in {methodName}; the call was dropped and " +
                      "the script keeps running.";
        if (dropped > 0)
        {
            message += $" {dropped} more from {methodName} were dropped since the last report.";
        }

        // A user exception can throw from its own Message or StackTrace.
        try
        {
            message += $"\n{ex.GetType().Name}: {ex.Message}\n{ex.StackTrace}";
        }
        catch
        {
            message += " The exception could not be described.";
        }

        Bridge.SafeWriteError(message);
    }
}
