using System;
using System.Numerics;
using System.Runtime.InteropServices;

namespace ScriptBridge;

[StructLayout(LayoutKind.Sequential)]
public unsafe struct EnvironmentBindings
{
    public delegate* unmanaged<IntPtr, SkySettings*, bool> getSky;
    public delegate* unmanaged<IntPtr, SkySettings*, void> setSky;
    public delegate* unmanaged<IntPtr, bool> has;
}

// Crosses to native code by pointer: the field order must match the C++ SkySettings.
[StructLayout(LayoutKind.Sequential)]
public struct SkySettings
{
    public Vector3 ZenithColor;
    public Vector3 HorizonColor;
    public Vector3 GroundColor;
    public float HorizonFalloff;
    public Vector3 DiscDirection;
    public Vector3 DiscColor;
    public float DiscRadius;
    public float DiscGlow;
    public float DiscGlowFalloff;
    public float StarIntensity;
    public float StarDensity;
}

// The sky around the scene. Reached via World.tryGetEnvironment like the other components; a change
// replicates to clients.
public unsafe class SceneEnvironment
{
    private readonly IntPtr _uuid;

    internal SceneEnvironment(string uuid)
    {
        _uuid = Marshal.StringToCoTaskMemUTF8(uuid);
    }

    ~SceneEnvironment()
    {
        Marshal.FreeCoTaskMem(_uuid);
    }

    // All zeros when the component is missing.
    public SkySettings getSky()
    {
        SkySettings sky = default;
        NativeBindings.Environment.getSky(_uuid, &sky);
        return sky;
    }

    public void setSky(SkySettings sky) => NativeBindings.Environment.setSky(_uuid, &sky);
}
