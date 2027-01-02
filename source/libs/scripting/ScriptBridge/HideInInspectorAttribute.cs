using System;

namespace ScriptBridge;

// Keeps an [ExposeToEditor] field out of the Inspector. It is still saved and restored over a hot reload.
[AttributeUsage(AttributeTargets.Field)]
public class HideInInspectorAttribute : Attribute
{
}
