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
    public delegate* unmanaged<IntPtr, FogSettings*, bool> getFog;
    public delegate* unmanaged<IntPtr, FogSettings*, void> setFog;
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

// Crosses to native code by pointer: the field order must match the C++ FogSettings.
[StructLayout(LayoutKind.Sequential)]
public struct FogSettings
{
    public Vector3 Color;
    public float Density;
    public float HeightFalloff;
    public float BaseHeight;
    public float Anisotropy;
    public float MaxDistance;
    public float AmbientIntensity;
}

// The sky and fog around the scene. Reached via World.tryGetEnvironment like the other components; a change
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

    // All zeros when the component is missing.
    public FogSettings getFog()
    {
        FogSettings fog = default;
        NativeBindings.Environment.getFog(_uuid, &fog);
        return fog;
    }

    public void setFog(FogSettings fog) => NativeBindings.Environment.setFog(_uuid, &fog);
}
