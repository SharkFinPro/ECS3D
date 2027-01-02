using System;

namespace ScriptBridge;

// A titled separator the Inspector draws above an [ExposeToEditor] field.
[AttributeUsage(AttributeTargets.Field)]
public class HeaderAttribute : Attribute
{
    public string Text { get; }

    public HeaderAttribute(string text) => Text = text;
}
