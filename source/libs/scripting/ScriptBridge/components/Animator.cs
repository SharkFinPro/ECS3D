using System;
using System.Runtime.InteropServices;

namespace ScriptBridge;

[StructLayout(LayoutKind.Sequential)]
public unsafe struct AnimatorBindings
{
    public delegate* unmanaged<IntPtr, IntPtr, float, float, bool> play;
    public delegate* unmanaged<IntPtr, IntPtr, float, float, bool> playClip;
    public delegate* unmanaged<IntPtr, float, void> stop;
    public delegate* unmanaged<IntPtr, float, void> setSpeed;
    public delegate* unmanaged<IntPtr, float> getSpeed;
    public delegate* unmanaged<IntPtr, float, float, void> setPhase;
    public delegate* unmanaged<IntPtr, float> getPhase;
    public delegate* unmanaged<IntPtr, IntPtr> getClipName;
    public delegate* unmanaged<IntPtr, bool> isFinished;
    public delegate* unmanaged<IntPtr, bool> has;
    public delegate* unmanaged<IntPtr, bool, void> setLoop;
    public delegate* unmanaged<IntPtr, bool> getLoop;
}

// What an object's Animator plays. Reached via World.tryGetAnimator.
//
// play() takes the name of a clip of the skeleton of the object's model, as the model file names it and not a name
// given to the asset in the editor, and playClip() a clip's uuid. Both return false, changing nothing, when there is
// no such clip, and start the clip again when it is the one playing. Without a startPhase (0..1 of the clip) it starts
// at the beginning, or at the end with a negative speed. A clip that does not loop, played and then turned backward,
// is at its beginning and so finishes at once: set the speed first. play("run", 0.2f, animator.getPhase()) keeps the
// feet in step, in one message.
//
// setSpeed() clamps to [-10, 10] and sends a change of 2% of the speed or more, so the speed playing can rest up to
// 2% from what was asked; getSpeed() returns what was asked, so small steps add up. setPhase() ignores a change under
// 1/500 of the clip, or at speed 0 only an unchanged phase. Non-finite numbers are ignored. A change replicates to
// clients. Only views fade between clips and glide to a phase: getPhase() is the server's, which is the new one at
// once.
//
// In a stopped scene or its preview nothing changes: play() returns false and the setters do nothing. The getters give
// what Play would start with, and isFinished() false.
public unsafe class Animator
{
    private readonly IntPtr _uuid;

    internal Animator(string uuid)
    {
        _uuid = Marshal.StringToCoTaskMemUTF8(uuid);
    }

    ~Animator()
    {
        Marshal.FreeCoTaskMem(_uuid);
    }

    public bool play(string clipName, float blendSeconds = 0.2f, float? startPhase = null) =>
        playWith(NativeBindings.Animator.play, clipName, blendSeconds, startPhase);

    public bool playClip(string clipUuid, float blendSeconds = 0.2f, float? startPhase = null) =>
        playWith(NativeBindings.Animator.playClip, clipUuid, blendSeconds, startPhase);

    public void stop(float blendSeconds = 0.2f) => NativeBindings.Animator.stop(_uuid, blendSeconds);

    public void setSpeed(float speed) => NativeBindings.Animator.setSpeed(_uuid, speed);

    public float getSpeed() => NativeBindings.Animator.getSpeed(_uuid);

    public void setPhase(float phase, float seconds = 0.0f) =>
        NativeBindings.Animator.setPhase(_uuid, phase, seconds);

    // 0 when no clip plays.
    public float getPhase() => NativeBindings.Animator.getPhase(_uuid);

    // A finished clip resumed with setLoop(true) raises no second finished event: there is one per play.
    public void setLoop(bool loop) => NativeBindings.Animator.setLoop(_uuid, loop);

    public bool getLoop() => NativeBindings.Animator.getLoop(_uuid);

    // "" when no clip plays.
    public string getClipName() =>
        Marshal.PtrToStringUTF8(NativeBindings.Animator.getClipName(_uuid)) ?? "";

    // Whether a clip that does not loop has reached the end it plays toward.
    public bool isFinished() => NativeBindings.Animator.isFinished(_uuid);

    private bool playWith(delegate* unmanaged<IntPtr, IntPtr, float, float, bool> native, string clip,
        float blendSeconds, float? startPhase)
    {
        var clipPtr = Marshal.StringToCoTaskMemUTF8(clip);
        try
        {
            return native(_uuid, clipPtr, blendSeconds, startPhase ?? float.NaN);
        }
        finally
        {
            Marshal.FreeCoTaskMem(clipPtr);
        }
    }
}
