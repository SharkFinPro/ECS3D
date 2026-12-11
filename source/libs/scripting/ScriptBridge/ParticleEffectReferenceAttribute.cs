using System;

namespace ScriptBridge;

// Marks an [ExposeToEditor] string field as holding a particle effect's uuid, so the editor draws a particle effect slot
// instead of a text box. The value stays the uuid string.
[AttributeUsage(AttributeTargets.Field)]
public class ParticleEffectReferenceAttribute : AssetReferenceAttribute
{
    public ParticleEffectReferenceAttribute() : base("particleEffect")
    {
    }
}
