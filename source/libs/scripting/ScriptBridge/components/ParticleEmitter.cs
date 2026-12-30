using System;
using System.Runtime.InteropServices;

namespace ScriptBridge;

[StructLayout(LayoutKind.Sequential)]
public unsafe struct ParticleEmitterBindings
{
    public delegate* unmanaged<IntPtr, IntPtr> getEffectUUID;
    public delegate* unmanaged<IntPtr, IntPtr, bool> setEffectUUID;
    public delegate* unmanaged<IntPtr, bool> getPlaying;
    public delegate* unmanaged<IntPtr, bool, void> setPlaying;
    public delegate* unmanaged<IntPtr, void> restart;
    public delegate* unmanaged<IntPtr, uint> getRestartSequence;
    public delegate* unmanaged<IntPtr, float> getSpeed;
    public delegate* unmanaged<IntPtr, float, void> setSpeed;
    public delegate* unmanaged<IntPtr, bool> getPlayOnStart;
    public delegate* unmanaged<IntPtr, bool, void> setPlayOnStart;
    public delegate* unmanaged<IntPtr, bool> getDestroyWhenFinished;
    public delegate* unmanaged<IntPtr, bool, void> setDestroyWhenFinished;
    public delegate* unmanaged<IntPtr, bool> has;
    public delegate* unmanaged<IntPtr, bool> getHiddenFromOwnCamera;
    public delegate* unmanaged<IntPtr, bool, void> setHiddenFromOwnCamera;
    public delegate* unmanaged<IntPtr, ulong> getVisibleToPlayers;
    public delegate* unmanaged<IntPtr, ulong, void> setVisibleToPlayers;
}

// Plays a particle effect on an object. Reached via World.tryGetParticleEmitter like the other components,
// since a script typically drives another object's effect rather than its own.
//
// setEffect takes an effect asset uuid (as shown by the editor's asset browser), or an empty string to clear it,
// and returns false without changing anything when the uuid does not name a registered particle effect. Every
// setter goes through the native component's own setter, so speed clamps to [0, 10] and a non-finite speed is
// ignored. Each change replicates to clients; restart() bumps getRestartSequence() and always replicates.
//
// hiddenFromOwnCamera leaves the object out of a view looking through its owner's camera: the nearest PlayerController
// at or above each of them holds the same slot. visibleToPlayers has bit n set for each player slot n (0 to 63) that sees it;
// showOnlyTo returns false, changing nothing, for a slot outside that range. These hide drawing only, not data.
public unsafe class ParticleEmitter
{
    private readonly IntPtr _uuid;

    internal ParticleEmitter(string uuid)
    {
        _uuid = Marshal.StringToCoTaskMemUTF8(uuid);
    }

    ~ParticleEmitter()
    {
        Marshal.FreeCoTaskMem(_uuid);
    }

    public string getEffectUUID() =>
        Marshal.PtrToStringUTF8(NativeBindings.ParticleEmitter.getEffectUUID(_uuid)) ?? "";

    public bool setEffect(string effectUUID)
    {
        var assetPtr = Marshal.StringToCoTaskMemUTF8(effectUUID);
        try
        {
            return NativeBindings.ParticleEmitter.setEffectUUID(_uuid, assetPtr);
        }
        finally
        {
            Marshal.FreeCoTaskMem(assetPtr);
        }
    }

    public bool getPlaying() => NativeBindings.ParticleEmitter.getPlaying(_uuid);

    public void setPlaying(bool playing) => NativeBindings.ParticleEmitter.setPlaying(_uuid, playing);

    public void play() => setPlaying(true);

    public void stop() => setPlaying(false);

    public void restart() => NativeBindings.ParticleEmitter.restart(_uuid);

    public uint getRestartSequence() => NativeBindings.ParticleEmitter.getRestartSequence(_uuid);

    public float getSpeed() => NativeBindings.ParticleEmitter.getSpeed(_uuid);

    public void setSpeed(float speed) => NativeBindings.ParticleEmitter.setSpeed(_uuid, speed);

    public bool getPlayOnStart() => NativeBindings.ParticleEmitter.getPlayOnStart(_uuid);

    public void setPlayOnStart(bool playOnStart) =>
        NativeBindings.ParticleEmitter.setPlayOnStart(_uuid, playOnStart);

    public bool getDestroyWhenFinished() => NativeBindings.ParticleEmitter.getDestroyWhenFinished(_uuid);

    public void setDestroyWhenFinished(bool destroyWhenFinished) =>
        NativeBindings.ParticleEmitter.setDestroyWhenFinished(_uuid, destroyWhenFinished);

    public bool getHiddenFromOwnCamera() => NativeBindings.ParticleEmitter.getHiddenFromOwnCamera(_uuid);

    public void setHiddenFromOwnCamera(bool hidden) => NativeBindings.ParticleEmitter.setHiddenFromOwnCamera(_uuid, hidden);

    public ulong getVisibleToPlayers() => NativeBindings.ParticleEmitter.getVisibleToPlayers(_uuid);

    public void setVisibleToPlayers(ulong players) => NativeBindings.ParticleEmitter.setVisibleToPlayers(_uuid, players);

    public bool showOnlyTo(int playerSlot)
    {
        if (playerSlot < 0 || playerSlot >= 64)
        {
            return false;
        }

        setVisibleToPlayers(1UL << playerSlot);
        return true;
    }

    public void showToAll() => setVisibleToPlayers(ulong.MaxValue);
}
