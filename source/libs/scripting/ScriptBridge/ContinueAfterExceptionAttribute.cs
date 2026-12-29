using System;

namespace ScriptBridge;

// Put on a script class to keep it running after it throws: only the failed call is dropped. Without it the
// first exception stops the script until a reload. Subclasses inherit it.
[AttributeUsage(AttributeTargets.Class, Inherited = true)]
public sealed class ContinueAfterExceptionAttribute : Attribute
{
}
