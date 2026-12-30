using System;

namespace ScriptBridge;

// Marks an [ExposeToEditor] string field as holding an audio asset's uuid, so the editor draws a sound slot
// instead of a text box. The value stays the uuid string.
[AttributeUsage(AttributeTargets.Field)]
public class AudioReferenceAttribute : AssetReferenceAttribute
{
    public AudioReferenceAttribute() : base("audio")
    {
    }
}
