using System;
using System.Numerics;
using System.Runtime.InteropServices;
using ScriptBridge;
using static ECS3DManagedTests.FakeNatives;

namespace ECS3DManagedTests;

internal static unsafe class FakeInputUtilsNatives
{
  [UnmanagedCallersOnly]
  private static byte InputKeyIsPressed(int key)
  {
    Rec("InputUtils.keyIsPressed", key);
    return Flag("InputUtils.keyIsPressed");
  }

  [UnmanagedCallersOnly]
  private static byte InputWindowIsFocused()
  {
    Rec("InputUtils.windowIsFocused");
    return Flag("InputUtils.windowIsFocused");
  }

  [UnmanagedCallersOnly]
  private static byte InputKeyIsPressedForObject(IntPtr u, int key)
  {
    Rec("InputUtils.keyIsPressedForObject", u, key);
    return FlagForKey("InputUtils.keyIsPressedForObject", key);
  }

  [UnmanagedCallersOnly]
  private static byte InputWindowIsFocusedForObject(IntPtr u)
  {
    Rec("InputUtils.windowIsFocusedForObject", u);
    return Flag("InputUtils.windowIsFocusedForObject");
  }

  [UnmanagedCallersOnly]
  private static void InputMousePositionForObject(IntPtr u, float* x, float* y)
  {
    Rec("InputUtils.mousePositionForObject", u);
    OutVec2("InputUtils.mousePositionForObject", x, y);
  }

  [UnmanagedCallersOnly]
  private static void InputMouseDeltaForObject(IntPtr u, float* x, float* y)
  {
    Rec("InputUtils.mouseDeltaForObject", u);
    OutVec2("InputUtils.mouseDeltaForObject", x, y);
  }

  [UnmanagedCallersOnly]
  private static float InputScrollForObject(IntPtr u)
  {
    Rec("InputUtils.scrollForObject", u);
    return Get<float>("InputUtils.scrollForObject");
  }

  [UnmanagedCallersOnly]
  private static byte InputMouseButtonForObject(IntPtr u, int button)
  {
    Rec("InputUtils.mouseButtonForObject", u, button);
    return Flag("InputUtils.mouseButtonForObject");
  }

  [UnmanagedCallersOnly]
  private static byte InputWasKeyPressedThisTickForObject(IntPtr u, int key)
  {
    Rec("InputUtils.wasKeyPressedThisTickForObject", u, key);
    return Flag("InputUtils.wasKeyPressedThisTickForObject");
  }

  [UnmanagedCallersOnly]
  private static byte InputWasKeyReleasedThisTickForObject(IntPtr u, int key)
  {
    Rec("InputUtils.wasKeyReleasedThisTickForObject", u, key);
    return Flag("InputUtils.wasKeyReleasedThisTickForObject");
  }

  [UnmanagedCallersOnly]
  private static byte InputCursorRayForObject(IntPtr u, float* origin, float* direction)
  {
    Rec("InputUtils.cursorRayForObject", u);
    OutVec3("InputUtils.cursorRayForObject.origin", origin, origin + 1, origin + 2);
    OutVec3("InputUtils.cursorRayForObject.direction", direction, direction + 1, direction + 2);
    return Flag("InputUtils.cursorRayForObject");
  }

  [UnmanagedCallersOnly]
  private static byte InputWasMouseButtonPressedThisTickForObject(IntPtr u, int button)
  {
    Rec("InputUtils.wasMouseButtonPressedThisTickForObject", u, button);
    return Flag("InputUtils.wasMouseButtonPressedThisTickForObject");
  }

  [UnmanagedCallersOnly]
  private static byte InputWasMouseButtonReleasedThisTickForObject(IntPtr u, int button)
  {
    Rec("InputUtils.wasMouseButtonReleasedThisTickForObject", u, button);
    return Flag("InputUtils.wasMouseButtonReleasedThisTickForObject");
  }

  [UnmanagedCallersOnly]
  private static byte InputWasKeyPressedThisTick(int key)
  {
    Rec("InputUtils.wasKeyPressedThisTick", key);
    return Flag("InputUtils.wasKeyPressedThisTick");
  }

  [UnmanagedCallersOnly]
  private static void InputViewSizeForObject(IntPtr u, float* width, float* height)
  {
    Rec("InputUtils.viewSizeForObject", u);
    OutVec2("InputUtils.viewSizeForObject", width, height);
  }

  [UnmanagedCallersOnly]
  private static void InputSetCursorLockedForObject(IntPtr u, byte locked)
  {
    Rec("InputUtils.setCursorLockedForObject", u, locked);
  }

  [UnmanagedCallersOnly]
  private static byte InputIsCursorLockedForObject(IntPtr u)
  {
    Rec("InputUtils.isCursorLockedForObject", u);
    return Flag("InputUtils.isCursorLockedForObject");
  }

  internal static InputUtilsBindings Make() => new()
  {
    keyIsPressed = (delegate* unmanaged<int, bool>)(void*)(delegate* unmanaged<int, byte>)&InputKeyIsPressed,
    windowIsFocused = (delegate* unmanaged<bool>)(void*)(delegate* unmanaged<byte>)&InputWindowIsFocused,
    keyIsPressedForObject = (delegate* unmanaged<IntPtr, int, bool>)(void*)
      (delegate* unmanaged<IntPtr, int, byte>)&InputKeyIsPressedForObject,
    windowIsFocusedForObject = (delegate* unmanaged<IntPtr, bool>)(void*)
      (delegate* unmanaged<IntPtr, byte>)&InputWindowIsFocusedForObject,
    mousePositionForObject = &InputMousePositionForObject,
    mouseDeltaForObject = &InputMouseDeltaForObject,
    scrollForObject = &InputScrollForObject,
    mouseButtonForObject = (delegate* unmanaged<IntPtr, int, bool>)(void*)
      (delegate* unmanaged<IntPtr, int, byte>)&InputMouseButtonForObject,
    wasKeyPressedThisTickForObject = (delegate* unmanaged<IntPtr, int, bool>)(void*)
      (delegate* unmanaged<IntPtr, int, byte>)&InputWasKeyPressedThisTickForObject,
    wasKeyReleasedThisTickForObject = (delegate* unmanaged<IntPtr, int, bool>)(void*)
      (delegate* unmanaged<IntPtr, int, byte>)&InputWasKeyReleasedThisTickForObject,
    cursorRayForObject = (delegate* unmanaged<IntPtr, float*, float*, bool>)(void*)
      (delegate* unmanaged<IntPtr, float*, float*, byte>)&InputCursorRayForObject,
    wasMouseButtonPressedThisTickForObject = (delegate* unmanaged<IntPtr, int, bool>)(void*)
      (delegate* unmanaged<IntPtr, int, byte>)&InputWasMouseButtonPressedThisTickForObject,
    wasMouseButtonReleasedThisTickForObject = (delegate* unmanaged<IntPtr, int, bool>)(void*)
      (delegate* unmanaged<IntPtr, int, byte>)&InputWasMouseButtonReleasedThisTickForObject,
    wasKeyPressedThisTick = (delegate* unmanaged<int, bool>)(void*)
      (delegate* unmanaged<int, byte>)&InputWasKeyPressedThisTick,
    viewSizeForObject = &InputViewSizeForObject,
    setCursorLockedForObject = (delegate* unmanaged<IntPtr, bool, void>)(void*)
      (delegate* unmanaged<IntPtr, byte, void>)&InputSetCursorLockedForObject,
    isCursorLockedForObject = (delegate* unmanaged<IntPtr, bool>)(void*)
      (delegate* unmanaged<IntPtr, byte>)&InputIsCursorLockedForObject
  };
}
