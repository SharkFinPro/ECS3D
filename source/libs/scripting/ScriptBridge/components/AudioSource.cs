using System;
using System.Runtime.InteropServices;

namespace ScriptBridge;

[StructLayout(LayoutKind.Sequential)]
public unsafe struct AudioSourceBindings
{
    public delegate* unmanaged<IntPtr, IntPtr> getClipUUID;
    public delegate* unmanaged<IntPtr, IntPtr, bool> setClipUUID;
    public delegate* unmanaged<IntPtr, byte> getGroup;
    public delegate* unmanaged<IntPtr, byte, void> setGroup;
    public delegate* unmanaged<IntPtr, bool> getLoop;
    public delegate* unmanaged<IntPtr, bool, void> setLoop;
    public delegate* unmanaged<IntPtr, float> getVolume;
    public delegate* unmanaged<IntPtr, float, void> setVolume;
    public delegate* unmanaged<IntPtr, float> getPitch;
    public delegate* unmanaged<IntPtr, float, void> setPitch;
    public delegate* unmanaged<IntPtr, bool> getSpatial;
    public delegate* unmanaged<IntPtr, bool, void> setSpatial;
    public delegate* unmanaged<IntPtr, float> getMinDistance;
    public delegate* unmanaged<IntPtr, float, void> setMinDistance;
    public delegate* unmanaged<IntPtr, float> getMaxDistance;
    public delegate* unmanaged<IntPtr, float, void> setMaxDistance;
    public delegate* unmanaged<IntPtr, bool> getPlayOnStart;
    public delegate* unmanaged<IntPtr, bool, void> setPlayOnStart;
    public delegate* unmanaged<IntPtr, bool> getPlaying;
    public delegate* unmanaged<IntPtr, bool, void> setPlaying;
    public delegate* unmanaged<IntPtr, void> restart;
    public delegate* unmanaged<IntPtr, uint> getRestartSequence;
    public delegate* unmanaged<IntPtr, bool> has;
}

// The mix bus a sound plays on. Values match the native AudioGroup.
public enum AudioGroup : byte
{
    Music = 0,
    Effects = 1,
    Voice = 2,
    Ambience = 3
}

// The sound on an object. Reached via World.tryGetAudioSource like the other components.
//
// setClip takes an audio asset uuid (as shown by the editor's asset browser), or an empty string to clear it, and
// returns false without changing anything when the uuid does not name a registered sound. Every setter goes
// through the native component's own setter: volume clamps to [0, 1], pitch to [0.1, 4] and the distances to
// their range, non-finite numbers and unknown groups are ignored, and getMaxDistance() is never below the min.
// Each change replicates to clients; restart() bumps getRestartSequence() and always replicates.
//
// The server does not know when a sound ends, so getPlaying() stays true after a one-shot has finished and play()
// then changes nothing. Call restart() to hear it again; restart() alone does not start a stopped source.
public unsafe class AudioSource
{
    private readonly IntPtr _uuid;

    internal AudioSource(string uuid)
    {
        _uuid = Marshal.StringToCoTaskMemUTF8(uuid);
    }

    ~AudioSource()
    {
        Marshal.FreeCoTaskMem(_uuid);
    }

    public string getClipUUID() =>
        Marshal.PtrToStringUTF8(NativeBindings.AudioSource.getClipUUID(_uuid)) ?? "";

    public bool setClip(string clipUUID)
    {
        var assetPtr = Marshal.StringToCoTaskMemUTF8(clipUUID);
        try
        {
            return NativeBindings.AudioSource.setClipUUID(_uuid, assetPtr);
        }
        finally
        {
            Marshal.FreeCoTaskMem(assetPtr);
        }
    }

    public AudioGroup getGroup() => (AudioGroup)NativeBindings.AudioSource.getGroup(_uuid);

    public void setGroup(AudioGroup group) => NativeBindings.AudioSource.setGroup(_uuid, (byte)group);

    public bool getLoop() => NativeBindings.AudioSource.getLoop(_uuid);

    public void setLoop(bool loop) => NativeBindings.AudioSource.setLoop(_uuid, loop);

    public float getVolume() => NativeBindings.AudioSource.getVolume(_uuid);

    public void setVolume(float volume) => NativeBindings.AudioSource.setVolume(_uuid, volume);

    public float getPitch() => NativeBindings.AudioSource.getPitch(_uuid);

    public void setPitch(float pitch) => NativeBindings.AudioSource.setPitch(_uuid, pitch);

    public bool getSpatial() => NativeBindings.AudioSource.getSpatial(_uuid);

    public void setSpatial(bool spatial) => NativeBindings.AudioSource.setSpatial(_uuid, spatial);

    public float getMinDistance() => NativeBindings.AudioSource.getMinDistance(_uuid);

    public void setMinDistance(float minDistance) => NativeBindings.AudioSource.setMinDistance(_uuid, minDistance);

    public float getMaxDistance() => NativeBindings.AudioSource.getMaxDistance(_uuid);

    public void setMaxDistance(float maxDistance) => NativeBindings.AudioSource.setMaxDistance(_uuid, maxDistance);

    public bool getPlayOnStart() => NativeBindings.AudioSource.getPlayOnStart(_uuid);

    public void setPlayOnStart(bool playOnStart) => NativeBindings.AudioSource.setPlayOnStart(_uuid, playOnStart);

    public bool getPlaying() => NativeBindings.AudioSource.getPlaying(_uuid);

    public void setPlaying(bool playing) => NativeBindings.AudioSource.setPlaying(_uuid, playing);

    public void play() => setPlaying(true);

    public void stop() => setPlaying(false);

    public void restart() => NativeBindings.AudioSource.restart(_uuid);

    public uint getRestartSequence() => NativeBindings.AudioSource.getRestartSequence(_uuid);
}
