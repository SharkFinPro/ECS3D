using System;

namespace ScriptBridge;

// A name an [ExposeToEditor] field had before, so a value saved under it still reaches the field.
[AttributeUsage(AttributeTargets.Field, AllowMultiple = true)]
public class FormerNameAttribute : Attribute
{
    public string Name { get; }

    public FormerNameAttribute(string name) => Name = name;
}
