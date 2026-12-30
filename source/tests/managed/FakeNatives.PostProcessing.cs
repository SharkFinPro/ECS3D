using System;
using System.Runtime.InteropServices;
using ScriptBridge;
using static ECS3DManagedTests.FakeNatives;

namespace ECS3DManagedTests;

internal static unsafe class FakePostProcessingNatives
{
  [UnmanagedCallersOnly]
  private static byte GetIsVolume(IntPtr u)
  {
    Rec("PostProcessing.getIsVolume", u);
    return Flag("PostProcessing.getIsVolume");
  }

  [UnmanagedCallersOnly]
  private static void SetIsVolume(IntPtr u, byte value) => Rec("PostProcessing.setIsVolume", u, value);

  [UnmanagedCallersOnly]
  private static float GetBlendDistance(IntPtr u)
  {
    Rec("PostProcessing.getBlendDistance", u);
    return Get<float>("PostProcessing.getBlendDistance");
  }

  [UnmanagedCallersOnly]
  private static void SetBlendDistance(IntPtr u, float value) => Rec("PostProcessing.setBlendDistance", u, value);

  [UnmanagedCallersOnly]
  private static int GetPriority(IntPtr u)
  {
    Rec("PostProcessing.getPriority", u);
    return Get<int>("PostProcessing.getPriority");
  }

  [UnmanagedCallersOnly]
  private static void SetPriority(IntPtr u, int value) => Rec("PostProcessing.setPriority", u, value);

  [UnmanagedCallersOnly]
  private static int GetToneMap(IntPtr u)
  {
    Rec("PostProcessing.getToneMap", u);
    return Get<int>("PostProcessing.getToneMap");
  }

  [UnmanagedCallersOnly]
  private static void SetToneMap(IntPtr u, int value) => Rec("PostProcessing.setToneMap", u, value);

  [UnmanagedCallersOnly]
  private static byte GetAutoExposure(IntPtr u)
  {
    Rec("PostProcessing.getAutoExposure", u);
    return Flag("PostProcessing.getAutoExposure");
  }

  [UnmanagedCallersOnly]
  private static void SetAutoExposure(IntPtr u, byte value) => Rec("PostProcessing.setAutoExposure", u, value);

  [UnmanagedCallersOnly]
  private static float GetExposureEv(IntPtr u)
  {
    Rec("PostProcessing.getExposureEv", u);
    return Get<float>("PostProcessing.getExposureEv");
  }

  [UnmanagedCallersOnly]
  private static void SetExposureEv(IntPtr u, float value) => Rec("PostProcessing.setExposureEv", u, value);

  [UnmanagedCallersOnly]
  private static byte GetBloom(IntPtr u)
  {
    Rec("PostProcessing.getBloom", u);
    return Flag("PostProcessing.getBloom");
  }

  [UnmanagedCallersOnly]
  private static void SetBloom(IntPtr u, byte value) => Rec("PostProcessing.setBloom", u, value);

  [UnmanagedCallersOnly]
  private static float GetBloomIntensity(IntPtr u)
  {
    Rec("PostProcessing.getBloomIntensity", u);
    return Get<float>("PostProcessing.getBloomIntensity");
  }

  [UnmanagedCallersOnly]
  private static void SetBloomIntensity(IntPtr u, float value) => Rec("PostProcessing.setBloomIntensity", u, value);

  [UnmanagedCallersOnly]
  private static float GetBloomThreshold(IntPtr u)
  {
    Rec("PostProcessing.getBloomThreshold", u);
    return Get<float>("PostProcessing.getBloomThreshold");
  }

  [UnmanagedCallersOnly]
  private static void SetBloomThreshold(IntPtr u, float value) => Rec("PostProcessing.setBloomThreshold", u, value);

  [UnmanagedCallersOnly]
  private static void GetVolumeSize(IntPtr u, float* x, float* y, float* z)
  {
    Rec("PostProcessing.getVolumeSize", u);
    OutVec3("PostProcessing.getVolumeSize", x, y, z);
  }

  [UnmanagedCallersOnly]
  private static void SetVolumeSize(IntPtr u, float x, float y, float z) =>
    Rec("PostProcessing.setVolumeSize", u, x, y, z);

  [UnmanagedCallersOnly]
  private static byte Has(IntPtr u)
  {
    Rec("PostProcessing.has", u);
    return Flag("PostProcessing.has");
  }

  // A native bool is a byte here, so those slots are retyped.
  internal static PostProcessingBindings Make() => new()
  {
    getIsVolume = (delegate* unmanaged<IntPtr, bool>)(void*)(delegate* unmanaged<IntPtr, byte>)&GetIsVolume,
    setIsVolume =
      (delegate* unmanaged<IntPtr, bool, void>)(void*)(delegate* unmanaged<IntPtr, byte, void>)&SetIsVolume,
    getBlendDistance = &GetBlendDistance,
    setBlendDistance = &SetBlendDistance,
    getPriority = &GetPriority,
    setPriority = &SetPriority,
    getToneMap = &GetToneMap,
    setToneMap = &SetToneMap,
    getAutoExposure = (delegate* unmanaged<IntPtr, bool>)(void*)(delegate* unmanaged<IntPtr, byte>)&GetAutoExposure,
    setAutoExposure =
      (delegate* unmanaged<IntPtr, bool, void>)(void*)(delegate* unmanaged<IntPtr, byte, void>)&SetAutoExposure,
    getExposureEv = &GetExposureEv,
    setExposureEv = &SetExposureEv,
    getBloom = (delegate* unmanaged<IntPtr, bool>)(void*)(delegate* unmanaged<IntPtr, byte>)&GetBloom,
    setBloom =
      (delegate* unmanaged<IntPtr, bool, void>)(void*)(delegate* unmanaged<IntPtr, byte, void>)&SetBloom,
    getBloomIntensity = &GetBloomIntensity,
    setBloomIntensity = &SetBloomIntensity,
    getBloomThreshold = &GetBloomThreshold,
    setBloomThreshold = &SetBloomThreshold,
    getVolumeSize = &GetVolumeSize,
    setVolumeSize = &SetVolumeSize,
    has = (delegate* unmanaged<IntPtr, bool>)(void*)(delegate* unmanaged<IntPtr, byte>)&Has
  };
}
