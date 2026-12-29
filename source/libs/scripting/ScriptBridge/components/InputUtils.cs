using System;
using System.Numerics;
using System.Runtime.InteropServices;

namespace ScriptBridge;

// GLFW mouse-button indices (0/1/2), used with PlayerInput.mouseButton.
public enum MouseButton
{
    Left   = 0,
    Right  = 1,
    Middle = 2,
}

public enum Key
{
    RIGHT  = 262,
    LEFT   = 263,
    DOWN   = 264,
    UP     = 265,

    SPACE  = 32,

    LEFTSHIFT    = 340,
    RIGHTSHIFT   = 344,
    LEFTCONTROL  = 341,
    RIGHTCONTROL = 345,
    LEFTALT      = 342,
    RIGHTALT     = 346,

    ESCAPE    = 256,
    ENTER     = 257,
    TAB       = 258,
    BACKSPACE = 259,

    // F2, F3, F10 and F11 belong to the apps.
    F1 = 290, F4 = 293, F5 = 294, F6 = 295, F7 = 296, F8 = 297, F9 = 298, F12 = 301,

    DIGIT0 = 48, DIGIT1 = 49, DIGIT2 = 50, DIGIT3 = 51, DIGIT4 = 52,
    DIGIT5 = 53, DIGIT6 = 54, DIGIT7 = 55, DIGIT8 = 56, DIGIT9 = 57,

    A = 65, B = 66, C = 67, D = 68, E = 69, F = 70,
    G = 71, H = 72, I = 73, J = 74, K = 75, L = 76,
    M = 77, N = 78, O = 79, P = 80, Q = 81, R = 82,
    S = 83, T = 84, U = 85, V = 86, W = 87, X = 88,
    Y = 89, Z = 90,
}

[StructLayout(LayoutKind.Sequential)]
public unsafe struct InputUtilsBindings
{
    public delegate* unmanaged<int, bool> keyIsPressed;
    public delegate* unmanaged<bool> windowIsFocused;
    // Per-player: resolve the object's PlayerController.playerSlot and read that player's input. New
    // fields go at the END to keep the layout matched with the native InputUtilsBindings struct.
    public delegate* unmanaged<IntPtr, int, bool> keyIsPressedForObject;
    public delegate* unmanaged<IntPtr, bool> windowIsFocusedForObject;
    public delegate* unmanaged<IntPtr, float*, float*, void> mousePositionForObject;
    public delegate* unmanaged<IntPtr, float*, float*, void> mouseDeltaForObject;
    public delegate* unmanaged<IntPtr, float> scrollForObject;
    public delegate* unmanaged<IntPtr, int, bool> mouseButtonForObject;
    public delegate* unmanaged<IntPtr, int, bool> wasKeyPressedThisTickForObject;
    public delegate* unmanaged<IntPtr, int, bool> wasKeyReleasedThisTickForObject;
    public delegate* unmanaged<IntPtr, float*, float*, bool> cursorRayForObject;
    public delegate* unmanaged<IntPtr, int, bool> wasMouseButtonPressedThisTickForObject;
    public delegate* unmanaged<IntPtr, int, bool> wasMouseButtonReleasedThisTickForObject;
    public delegate* unmanaged<int, bool> wasKeyPressedThisTick;
    public delegate* unmanaged<IntPtr, float*, float*, void> viewSizeForObject;
    public delegate* unmanaged<IntPtr, bool, void> setCursorLockedForObject;
    public delegate* unmanaged<IntPtr, bool> isCursorLockedForObject;
}

// Player-agnostic input: reads the aggregate across all players (a key is pressed if any player presses
// it). For a specific player's input, use ScriptBase.input (backed by PlayerInput) instead.
public static unsafe class InputUtils
{
    private static bool keyIsPressed(int key) => NativeBindings.InputUtils.keyIsPressed(key);

    public static bool keyIsPressed(Key key) => keyIsPressed((int)key);

    // True only on a tick some player pressed the key.
    public static bool wasPressedThisTick(Key key) => NativeBindings.InputUtils.wasKeyPressedThisTick((int)key);

    public static bool windowIsFocused() => NativeBindings.InputUtils.windowIsFocused();
}

// A single player's input, scoped to the object it was constructed from: it reads only that object's
// player slot (via its PlayerController). ScriptBase exposes one as `input`, bound to the script's own
// object, so `input.keyIsPressed(Key.W)` reads this player and no other. Reads as "nothing pressed" when
// the object has no PlayerController.
public sealed unsafe class PlayerInput
{
    private readonly IntPtr _uuid;

    internal PlayerInput(string uuid)
    {
        _uuid = Marshal.StringToCoTaskMemUTF8(uuid);
    }

    ~PlayerInput()
    {
        Marshal.FreeCoTaskMem(_uuid);
    }

    public bool keyIsPressed(Key key) => NativeBindings.InputUtils.keyIsPressedForObject(_uuid, (int)key);

    // True only on the tick the key transitions down / up (edge), vs. keyIsPressed which is level. A tap between
    // two ticks reports both on the same tick.
    public bool wasPressedThisTick(Key key) => NativeBindings.InputUtils.wasKeyPressedThisTickForObject(_uuid, (int)key);

    public bool wasReleasedThisTick(Key key) => NativeBindings.InputUtils.wasKeyReleasedThisTickForObject(_uuid, (int)key);

    public bool windowIsFocused() => NativeBindings.InputUtils.windowIsFocusedForObject(_uuid);

    // Absolute cursor position in window pixels.
    public Vector2 mousePosition()
    {
        float x = 0, y = 0;
        NativeBindings.InputUtils.mousePositionForObject(_uuid, &x, &y);
        return new Vector2(x, y);
    }

    // The size of the player's scene view in pixels. Zero until their client has sent one.
    public Vector2 viewSize()
    {
        float width = 0, height = 0;
        NativeBindings.InputUtils.viewSizeForObject(_uuid, &width, &height);
        return new Vector2(width, height);
    }

    // Cursor movement over this tick (sums every frame the client sent since the last tick).
    public Vector2 mouseDelta()
    {
        float x = 0, y = 0;
        NativeBindings.InputUtils.mouseDeltaForObject(_uuid, &x, &y);
        return new Vector2(x, y);
    }

    // Vertical scroll-wheel movement over this tick.
    public float scroll() => NativeBindings.InputUtils.scrollForObject(_uuid);

    public bool mouseButton(MouseButton button) => NativeBindings.InputUtils.mouseButtonForObject(_uuid, (int)button);

    public bool mouseButtonPressed(MouseButton button) =>
        NativeBindings.InputUtils.wasMouseButtonPressedThisTickForObject(_uuid, (int)button);

    public bool mouseButtonReleased(MouseButton button) =>
        NativeBindings.InputUtils.wasMouseButtonReleasedThisTickForObject(_uuid, (int)button);

    // Asks this player's view to hide and lock the cursor, so mouseDelta turns without end. The view frees it on
    // Escape, lost focus or an open menu, and sends no mouse movement while it is free. A click in the scene view
    // takes it back. The wish belongs to this object: it holds for whichever player the object's PlayerController
    // names, and ends with the object or when the scene stops.
    public void setCursorLocked(bool locked) => NativeBindings.InputUtils.setCursorLockedForObject(_uuid, locked);

    // This object's own wish, not whether the view holds the cursor at this moment.
    public bool isCursorLocked() => NativeBindings.InputUtils.isCursorLockedForObject(_uuid);

    // The world ray under the cursor, for World.raycast. False when the player's view has no scene camera
    // or the cursor is outside it.
    public bool tryGetCursorRay(out Vector3 origin, out Vector3 direction)
    {
        float* ray = stackalloc float[6];
        var found = NativeBindings.InputUtils.cursorRayForObject(_uuid, ray, ray + 3);
        origin = new Vector3(ray[0], ray[1], ray[2]);
        direction = new Vector3(ray[3], ray[4], ray[5]);
        return found;
    }
}