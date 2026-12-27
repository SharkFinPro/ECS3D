using System;

namespace ScriptBridge;

// Marks an [ExposeToEditor] Vector3 field as a color, so the editor draws a color picker instead of three
// drags. The value stays the Vector3.
[AttributeUsage(AttributeTargets.Field)]
public class ColorAttribute : Attribute
{
}
