using System;

namespace ScriptBridge;

// Marks an [ExposeToEditor] string field as holding a scene object's uuid, "" for none. The editor offers the
// scene's objects, and a copy of the object tree moves the reference to the copy.
[AttributeUsage(AttributeTargets.Field)]
public class ObjectReferenceAttribute : Attribute
{
}
