using System;

namespace ScriptBridge;

// Limits the Inspector of an [ExposeToEditor] float or int field to a slider between min and max. The field itself
// can still hold any value.
[AttributeUsage(AttributeTargets.Field)]
public class RangeAttribute : Attribute
{
    public float Min { get; }
    public float Max { get; }

    public RangeAttribute(float min, float max)
    {
        Min = min;
        Max = max;
    }
}
