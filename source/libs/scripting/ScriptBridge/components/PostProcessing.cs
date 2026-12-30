using System;
using System.Numerics;
using System.Runtime.InteropServices;

namespace ScriptBridge;

[StructLayout(LayoutKind.Sequential)]
public unsafe struct PostProcessingBindings
{
    public delegate* unmanaged<IntPtr, bool> getIsVolume;
    public delegate* unmanaged<IntPtr, bool, void> setIsVolume;
    public delegate* unmanaged<IntPtr, float*, float*, float*, void> getVolumeSize;
    public delegate* unmanaged<IntPtr, float, float, float, void> setVolumeSize;
    public delegate* unmanaged<IntPtr, float> getBlendDistance;
    public delegate* unmanaged<IntPtr, float, void> setBlendDistance;
    public delegate* unmanaged<IntPtr, int> getPriority;
    public delegate* unmanaged<IntPtr, int, void> setPriority;
    public delegate* unmanaged<IntPtr, int> getToneMap;
    public delegate* unmanaged<IntPtr, int, void> setToneMap;
    public delegate* unmanaged<IntPtr, bool> getAutoExposure;
    public delegate* unmanaged<IntPtr, bool, void> setAutoExposure;
    public delegate* unmanaged<IntPtr, float> getExposureEv;
    public delegate* unmanaged<IntPtr, float, void> setExposureEv;
    public delegate* unmanaged<IntPtr, bool> getBloom;
    public delegate* unmanaged<IntPtr, bool, void> setBloom;
    public delegate* unmanaged<IntPtr, float> getBloomIntensity;
    public delegate* unmanaged<IntPtr, float, void> setBloomIntensity;
    public delegate* unmanaged<IntPtr, float> getBloomThreshold;
    public delegate* unmanaged<IntPtr, float, void> setBloomThreshold;
    public delegate* unmanaged<IntPtr, bool> has;
}

// Values match the native postProcessing::ToneMap enum.
public enum ToneMap
{
    Clamp = 0,
    Reinhard = 1,
    AcesFitted = 2,
    KhronosPbrNeutral = 3
}

// The tone mapping, exposure and bloom the scene sets over each player's own. Reached via
// World.tryGetPostProcessing like the other components; a change replicates to clients. Numbers are clamped to
// their ranges, a non-finite one is ignored, and so is an unknown tone map.
public unsafe class PostProcessing
{
    private readonly IntPtr _uuid;

    internal PostProcessing(string uuid)
    {
        _uuid = Marshal.StringToCoTaskMemUTF8(uuid);
    }

    ~PostProcessing()
    {
        Marshal.FreeCoTaskMem(_uuid);
    }

    // Off applies everywhere; on applies in and around the box.
    public bool getIsVolume() => NativeBindings.PostProcessing.getIsVolume(_uuid);

    public void setIsVolume(bool isVolume) => NativeBindings.PostProcessing.setIsVolume(_uuid, isVolume);

    // Full edge lengths of the box along the object's rotated axes, multiplied by its world scale; 0 to 1000000.
    public Vector3 getVolumeSize()
    {
        float x = 0, y = 0, z = 0;
        NativeBindings.PostProcessing.getVolumeSize(_uuid, &x, &y, &z);

        return new Vector3(x, y, z);
    }

    public void setVolumeSize(float x, float y, float z) =>
        NativeBindings.PostProcessing.setVolumeSize(_uuid, x, y, z);

    public void setVolumeSize(Vector3 volumeSize) => setVolumeSize(volumeSize.X, volumeSize.Y, volumeSize.Z);

    // Width of the soft border outside the box in world units, 0 to 1000000.
    public float getBlendDistance() => NativeBindings.PostProcessing.getBlendDistance(_uuid);

    public void setBlendDistance(float blendDistance) =>
        NativeBindings.PostProcessing.setBlendDistance(_uuid, blendDistance);

    // Higher goes over lower.
    public int getPriority() => NativeBindings.PostProcessing.getPriority(_uuid);

    public void setPriority(int priority) => NativeBindings.PostProcessing.setPriority(_uuid, priority);

    public ToneMap getToneMap() => (ToneMap)NativeBindings.PostProcessing.getToneMap(_uuid);

    public void setToneMap(ToneMap toneMap) => NativeBindings.PostProcessing.setToneMap(_uuid, (int)toneMap);

    public bool getAutoExposure() => NativeBindings.PostProcessing.getAutoExposure(_uuid);

    public void setAutoExposure(bool autoExposure) =>
        NativeBindings.PostProcessing.setAutoExposure(_uuid, autoExposure);

    // -10 to 10, added to the automatic exposure when that is on.
    public float getExposureEv() => NativeBindings.PostProcessing.getExposureEv(_uuid);

    public void setExposureEv(float exposureEv) =>
        NativeBindings.PostProcessing.setExposureEv(_uuid, exposureEv);

    public bool getBloom() => NativeBindings.PostProcessing.getBloom(_uuid);

    public void setBloom(bool bloom) => NativeBindings.PostProcessing.setBloom(_uuid, bloom);

    // 0 to 1.
    public float getBloomIntensity() => NativeBindings.PostProcessing.getBloomIntensity(_uuid);

    public void setBloomIntensity(float bloomIntensity) =>
        NativeBindings.PostProcessing.setBloomIntensity(_uuid, bloomIntensity);

    // 0 to 10.
    public float getBloomThreshold() => NativeBindings.PostProcessing.getBloomThreshold(_uuid);

    public void setBloomThreshold(float bloomThreshold) =>
        NativeBindings.PostProcessing.setBloomThreshold(_uuid, bloomThreshold);
}
