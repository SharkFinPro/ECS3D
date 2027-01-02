using System;

namespace ScriptBridge;

// Marks an [ExposeToEditor] string field as holding an animation clip's uuid, so the editor draws a clip slot
// instead of a text box. The value stays the uuid string.
[AttributeUsage(AttributeTargets.Field)]
public class AnimationClipReferenceAttribute : AssetReferenceAttribute
{
    public AnimationClipReferenceAttribute() : base("animationClip")
    {
    }
}
