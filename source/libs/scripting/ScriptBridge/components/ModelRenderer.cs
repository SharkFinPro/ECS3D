using System;
using System.Numerics;
using System.Runtime.InteropServices;

namespace ScriptBridge;

[StructLayout(LayoutKind.Sequential)]
public unsafe struct ModelRendererBindings
{
    public delegate* unmanaged<IntPtr, IntPtr> getModelUUID;
    public delegate* unmanaged<IntPtr, IntPtr> getTextureUUID;
    public delegate* unmanaged<IntPtr, bool> getShouldRender;
    public delegate* unmanaged<IntPtr, IntPtr, bool> setModelUUID;
    public delegate* unmanaged<IntPtr, IntPtr, bool> setTextureUUID;
    public delegate* unmanaged<IntPtr, bool, void> setShouldRender;
    public delegate* unmanaged<IntPtr, bool> has;
    public delegate* unmanaged<IntPtr, bool> getTwoSided;
    public delegate* unmanaged<IntPtr, bool, void> setTwoSided;
    public delegate* unmanaged<IntPtr, float*, float*, void> getTextureOffset;
    public delegate* unmanaged<IntPtr, float, float, void> setTextureOffset;
    public delegate* unmanaged<IntPtr, float*, float*, void> getTextureScale;
    public delegate* unmanaged<IntPtr, float, float, void> setTextureScale;
    public delegate* unmanaged<IntPtr, float*, float*, void> getTextureScrollSpeed;
    public delegate* unmanaged<IntPtr, float, float, void> setTextureScrollSpeed;
    public delegate* unmanaged<IntPtr, float> getAlphaCutoff;
    public delegate* unmanaged<IntPtr, float, void> setAlphaCutoff;
    public delegate* unmanaged<IntPtr, bool> getHiddenFromOwnCamera;
    public delegate* unmanaged<IntPtr, bool, void> setHiddenFromOwnCamera;
    public delegate* unmanaged<IntPtr, ulong> getVisibleToPlayers;
    public delegate* unmanaged<IntPtr, ulong, void> setVisibleToPlayers;
}

// What an object looks like: its model/texture asset and whether it renders at all. Reached via
// World.tryGetModelRenderer like Transform/RigidBody, since a script typically changes another object's
// appearance rather than its own.
//
// Texels of the texture with less alpha than the cutoff are cut out; 0 is off, and it is clamped to [0, 1].
//
// The texture is sampled at uv * scale + offset, then scrolled at the scroll speed in repeats per second. Each view
// runs its own scroll, so a script that only sets a speed sends nothing per tick. A non-finite value is ignored.
//
// setModel/setTexture take an asset uuid (as shown by the editor's asset browser) and return false without
// changing anything when it doesn't name a registered asset of the right type - swapping in a texture uuid
// for the model (or vice versa) fails safely instead of corrupting the renderer.
//
// hiddenFromOwnCamera leaves the object out of a view looking through its owner's camera: the nearest PlayerController
// at or above each of them holds the same slot. visibleToPlayers has bit n set for each player slot n (0 to 63) that sees it;
// showOnlyTo returns false, changing nothing, for a slot outside that range. These hide drawing only, not data.
public unsafe class ModelRenderer
{
    private readonly IntPtr _uuid;

    internal ModelRenderer(string uuid)
    {
        _uuid = Marshal.StringToCoTaskMemUTF8(uuid);
    }

    ~ModelRenderer()
    {
        Marshal.FreeCoTaskMem(_uuid);
    }

    public string getModelUUID() =>
        Marshal.PtrToStringUTF8(NativeBindings.ModelRenderer.getModelUUID(_uuid)) ?? "";

    public string getTextureUUID() =>
        Marshal.PtrToStringUTF8(NativeBindings.ModelRenderer.getTextureUUID(_uuid)) ?? "";

    public bool getShouldRender() => NativeBindings.ModelRenderer.getShouldRender(_uuid);

    public bool setModel(string modelUUID)
    {
        var assetPtr = Marshal.StringToCoTaskMemUTF8(modelUUID);
        try
        {
            return NativeBindings.ModelRenderer.setModelUUID(_uuid, assetPtr);
        }
        finally
        {
            Marshal.FreeCoTaskMem(assetPtr);
        }
    }

    public bool setTexture(string textureUUID)
    {
        var assetPtr = Marshal.StringToCoTaskMemUTF8(textureUUID);
        try
        {
            return NativeBindings.ModelRenderer.setTextureUUID(_uuid, assetPtr);
        }
        finally
        {
            Marshal.FreeCoTaskMem(assetPtr);
        }
    }

    public void setShouldRender(bool shouldRender) =>
        NativeBindings.ModelRenderer.setShouldRender(_uuid, shouldRender);

    public bool getTwoSided() => NativeBindings.ModelRenderer.getTwoSided(_uuid);

    public void setTwoSided(bool twoSided) => NativeBindings.ModelRenderer.setTwoSided(_uuid, twoSided);

    public float getAlphaCutoff() => NativeBindings.ModelRenderer.getAlphaCutoff(_uuid);

    public void setAlphaCutoff(float alphaCutoff) =>
        NativeBindings.ModelRenderer.setAlphaCutoff(_uuid, alphaCutoff);

    public Vector2 getTextureOffset()
    {
        float x = 0, y = 0;
        NativeBindings.ModelRenderer.getTextureOffset(_uuid, &x, &y);

        return new Vector2(x, y);
    }

    public void setTextureOffset(float x, float y) => NativeBindings.ModelRenderer.setTextureOffset(_uuid, x, y);

    public void setTextureOffset(Vector2 offset) => setTextureOffset(offset.X, offset.Y);

    public Vector2 getTextureScale()
    {
        float x = 0, y = 0;
        NativeBindings.ModelRenderer.getTextureScale(_uuid, &x, &y);

        return new Vector2(x, y);
    }

    public void setTextureScale(float x, float y) => NativeBindings.ModelRenderer.setTextureScale(_uuid, x, y);

    public void setTextureScale(Vector2 scale) => setTextureScale(scale.X, scale.Y);

    public Vector2 getTextureScrollSpeed()
    {
        float x = 0, y = 0;
        NativeBindings.ModelRenderer.getTextureScrollSpeed(_uuid, &x, &y);

        return new Vector2(x, y);
    }

    public void setTextureScrollSpeed(float x, float y) =>
        NativeBindings.ModelRenderer.setTextureScrollSpeed(_uuid, x, y);

    public void setTextureScrollSpeed(Vector2 speed) => setTextureScrollSpeed(speed.X, speed.Y);

    public bool getHiddenFromOwnCamera() => NativeBindings.ModelRenderer.getHiddenFromOwnCamera(_uuid);

    public void setHiddenFromOwnCamera(bool hidden) => NativeBindings.ModelRenderer.setHiddenFromOwnCamera(_uuid, hidden);

    public ulong getVisibleToPlayers() => NativeBindings.ModelRenderer.getVisibleToPlayers(_uuid);

    public void setVisibleToPlayers(ulong players) => NativeBindings.ModelRenderer.setVisibleToPlayers(_uuid, players);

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
