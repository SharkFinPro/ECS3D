using System;

namespace ECS3DLauncher.Services;

public sealed class UpdateFeedException : Exception
{
    public UpdateFeedException(string message)
        : base(message)
    {
    }

    public UpdateFeedException(string message, Exception innerException)
        : base(message, innerException)
    {
    }
}