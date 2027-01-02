using System;

namespace ScriptBridge;

// Text the Inspector shows on hover over an [ExposeToEditor] field.
[AttributeUsage(AttributeTargets.Field)]
public class TooltipAttribute : Attribute
{
    public string Text { get; }

    public TooltipAttribute(string text) => Text = text;
}
