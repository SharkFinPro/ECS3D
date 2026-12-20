using System;

namespace ECS3DLauncher.Services;

public sealed class UpdateInstallException : Exception
{
    public UpdateInstallException(string message) : base(message)
    {
    }

    public UpdateInstallException(string message, Exception innerException) : base(message, innerException)
    {
    }
}