using System;
using System.Runtime.InteropServices;

namespace ScriptBridge;

[StructLayout(LayoutKind.Sequential)]
public unsafe struct AudioListenerBindings
{
    public delegate* unmanaged<IntPtr, bool> getActive;
    public delegate* unmanaged<IntPtr, bool, void> setActive;
    public delegate* unmanaged<IntPtr, bool> has;
}

// Where the scene is heard from. Reached via World.tryGetAudioListener like the other components; a change
// replicates to clients.
public unsafe class AudioListener
{
    private readonly IntPtr _uuid;

    internal AudioListener(string uuid)
    {
        _uuid = Marshal.StringToCoTaskMemUTF8(uuid);
    }

    ~AudioListener()
    {
        Marshal.FreeCoTaskMem(_uuid);
    }

    public bool getActive() => NativeBindings.AudioListener.getActive(_uuid);

    public void setActive(bool active) => NativeBindings.AudioListener.setActive(_uuid, active);
}
