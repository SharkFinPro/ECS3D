using System;

namespace ECS3DLauncher.Services;

public sealed class PackageVerificationException : Exception
{
    public PackageVerificationException(string message)
        : base(message)
    {
    }

    public PackageVerificationException(string message, Exception innerException)
        : base(message, innerException)
    {
    }
}
