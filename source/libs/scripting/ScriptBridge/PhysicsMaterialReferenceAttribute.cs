using System;

namespace ScriptBridge;

// Marks an [ExposeToEditor] string field as holding a physics material's uuid, so the editor draws a material slot
// instead of a text box. The value stays the uuid string.
[AttributeUsage(AttributeTargets.Field)]
public class PhysicsMaterialReferenceAttribute : AssetReferenceAttribute
{
    public PhysicsMaterialReferenceAttribute() : base("physicsMaterial")
    {
    }
}
