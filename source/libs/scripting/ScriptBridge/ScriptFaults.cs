using System;
using System.Runtime.InteropServices;

namespace ScriptBridge;

[StructLayout(LayoutKind.Sequential)]
public unsafe struct ScriptFaultBindings
{
    public delegate* unmanaged<IntPtr, IntPtr, IntPtr, IntPtr, void> report;
}

// Tells the server which script an exception stopped. It does nothing until the binding is registered.
internal static unsafe class ScriptFaults
{
    internal static void Report(string uuid, string className, string methodName, string message)
    {
        if (NativeBindings.ScriptFault.report == null)
        {
            return;
        }

        var uuidPtr = Marshal.StringToCoTaskMemUTF8(uuid);
        var classNamePtr = Marshal.StringToCoTaskMemUTF8(className);
        var methodPtr = Marshal.StringToCoTaskMemUTF8(methodName);
        var messagePtr = Marshal.StringToCoTaskMemUTF8(message);
        try
        {
            NativeBindings.ScriptFault.report(uuidPtr, classNamePtr, methodPtr, messagePtr);
        }
        finally
        {
            Marshal.FreeCoTaskMem(uuidPtr);
            Marshal.FreeCoTaskMem(classNamePtr);
            Marshal.FreeCoTaskMem(methodPtr);
            Marshal.FreeCoTaskMem(messagePtr);
        }
    }
}
