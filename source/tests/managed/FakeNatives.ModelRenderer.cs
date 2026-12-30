using System;
using System.Numerics;
using System.Runtime.InteropServices;
using ScriptBridge;
using static ECS3DManagedTests.FakeNatives;

namespace ECS3DManagedTests;

internal static unsafe class FakeModelRendererNatives
{
  [UnmanagedCallersOnly]
  private static IntPtr ModelGetModelUuid(IntPtr u)
  {
    Rec("ModelRenderer.getModelUUID", u);
    return Get<IntPtr>("ModelRenderer.getModelUUID");
  }

  [UnmanagedCallersOnly]
  private static IntPtr ModelGetTextureUuid(IntPtr u)
  {
    Rec("ModelRenderer.getTextureUUID", u);
    return Get<IntPtr>("ModelRenderer.getTextureUUID");
  }

  [UnmanagedCallersOnly]
  private static byte ModelGetShouldRender(IntPtr u)
  {
    Rec("ModelRenderer.getShouldRender", u);
    return Flag("ModelRenderer.getShouldRender");
  }

  [UnmanagedCallersOnly]
  private static byte ModelSetModelUuid(IntPtr u, IntPtr asset)
  {
    Rec("ModelRenderer.setModelUUID", u, asset);
    return Flag("ModelRenderer.setModelUUID");
  }

  [UnmanagedCallersOnly]
  private static byte ModelSetTextureUuid(IntPtr u, IntPtr asset)
  {
    Rec("ModelRenderer.setTextureUUID", u, asset);
    return Flag("ModelRenderer.setTextureUUID");
  }

  [UnmanagedCallersOnly]
  private static void ModelSetShouldRender(IntPtr u, byte value) => Rec("ModelRenderer.setShouldRender", u, value);

  [UnmanagedCallersOnly]
  private static byte ModelHas(IntPtr u)
  {
    Rec("ModelRenderer.has", u);
    return Flag("ModelRenderer.has");
  }

  [UnmanagedCallersOnly]
  private static byte ModelGetTwoSided(IntPtr u)
  {
    Rec("ModelRenderer.getTwoSided", u);
    return Flag("ModelRenderer.getTwoSided");
  }

  [UnmanagedCallersOnly]
  private static void ModelSetTwoSided(IntPtr u, byte value) => Rec("ModelRenderer.setTwoSided", u, value);

  [UnmanagedCallersOnly]
  private static void ModelGetTextureOffset(IntPtr u, float* x, float* y)
  {
    Rec("ModelRenderer.getTextureOffset", u);
    var value = Get<Vector2>("ModelRenderer.getTextureOffset");
    *x = value.X;
    *y = value.Y;
  }

  [UnmanagedCallersOnly]
  private static void ModelSetTextureOffset(IntPtr u, float x, float y) =>
    Rec("ModelRenderer.setTextureOffset", u, x, y);

  [UnmanagedCallersOnly]
  private static void ModelGetTextureScale(IntPtr u, float* x, float* y)
  {
    Rec("ModelRenderer.getTextureScale", u);
    var value = Get<Vector2>("ModelRenderer.getTextureScale");
    *x = value.X;
    *y = value.Y;
  }

  [UnmanagedCallersOnly]
  private static void ModelSetTextureScale(IntPtr u, float x, float y) =>
    Rec("ModelRenderer.setTextureScale", u, x, y);

  [UnmanagedCallersOnly]
  private static void ModelGetTextureScrollSpeed(IntPtr u, float* x, float* y)
  {
    Rec("ModelRenderer.getTextureScrollSpeed", u);
    var value = Get<Vector2>("ModelRenderer.getTextureScrollSpeed");
    *x = value.X;
    *y = value.Y;
  }

  [UnmanagedCallersOnly]
  private static void ModelSetTextureScrollSpeed(IntPtr u, float x, float y) =>
    Rec("ModelRenderer.setTextureScrollSpeed", u, x, y);

  [UnmanagedCallersOnly]
  private static float ModelGetAlphaCutoff(IntPtr u)
  {
    Rec("ModelRenderer.getAlphaCutoff", u);
    return Get<float>("ModelRenderer.getAlphaCutoff");
  }

  [UnmanagedCallersOnly]
  private static void ModelSetAlphaCutoff(IntPtr u, float value) => Rec("ModelRenderer.setAlphaCutoff", u, value);

  [UnmanagedCallersOnly]
  private static byte ModelGetHiddenFromOwnCamera(IntPtr u)
  {
    Rec("ModelRenderer.getHiddenFromOwnCamera", u);
    return Flag("ModelRenderer.getHiddenFromOwnCamera");
  }

  [UnmanagedCallersOnly]
  private static void ModelSetHiddenFromOwnCamera(IntPtr u, byte value) =>
    Rec("ModelRenderer.setHiddenFromOwnCamera", u, value);

  [UnmanagedCallersOnly]
  private static ulong ModelGetVisibleToPlayers(IntPtr u)
  {
    Rec("ModelRenderer.getVisibleToPlayers", u);
    return Get<ulong>("ModelRenderer.getVisibleToPlayers");
  }

  [UnmanagedCallersOnly]
  private static void ModelSetVisibleToPlayers(IntPtr u, ulong value) =>
    Rec("ModelRenderer.setVisibleToPlayers", u, value);

  internal static ModelRendererBindings Make() => new()
  {
    getModelUUID = &ModelGetModelUuid,
    getTextureUUID = &ModelGetTextureUuid,
    getShouldRender =
      (delegate* unmanaged<IntPtr, bool>)(void*)(delegate* unmanaged<IntPtr, byte>)&ModelGetShouldRender,
    setModelUUID = (delegate* unmanaged<IntPtr, IntPtr, bool>)(void*)
      (delegate* unmanaged<IntPtr, IntPtr, byte>)&ModelSetModelUuid,
    setTextureUUID = (delegate* unmanaged<IntPtr, IntPtr, bool>)(void*)
      (delegate* unmanaged<IntPtr, IntPtr, byte>)&ModelSetTextureUuid,
    setShouldRender = (delegate* unmanaged<IntPtr, bool, void>)(void*)
      (delegate* unmanaged<IntPtr, byte, void>)&ModelSetShouldRender,
    has = (delegate* unmanaged<IntPtr, bool>)(void*)(delegate* unmanaged<IntPtr, byte>)&ModelHas,
    getTwoSided = (delegate* unmanaged<IntPtr, bool>)(void*)(delegate* unmanaged<IntPtr, byte>)&ModelGetTwoSided,
    setTwoSided = (delegate* unmanaged<IntPtr, bool, void>)(void*)
      (delegate* unmanaged<IntPtr, byte, void>)&ModelSetTwoSided,
    getTextureOffset = &ModelGetTextureOffset,
    setTextureOffset = &ModelSetTextureOffset,
    getTextureScale = &ModelGetTextureScale,
    setTextureScale = &ModelSetTextureScale,
    getTextureScrollSpeed = &ModelGetTextureScrollSpeed,
    setTextureScrollSpeed = &ModelSetTextureScrollSpeed,
    getAlphaCutoff = &ModelGetAlphaCutoff,
    setAlphaCutoff = &ModelSetAlphaCutoff,
    getHiddenFromOwnCamera = (delegate* unmanaged<IntPtr, bool>)(void*)
      (delegate* unmanaged<IntPtr, byte>)&ModelGetHiddenFromOwnCamera,
    setHiddenFromOwnCamera = (delegate* unmanaged<IntPtr, bool, void>)(void*)
      (delegate* unmanaged<IntPtr, byte, void>)&ModelSetHiddenFromOwnCamera,
    getVisibleToPlayers = &ModelGetVisibleToPlayers,
    setVisibleToPlayers = &ModelSetVisibleToPlayers
  };
}
