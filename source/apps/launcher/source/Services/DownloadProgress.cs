using System;

namespace ECS3DLauncher.Services;

public readonly record struct DownloadProgress(long Received, long Total)
{
    public double Fraction => Total <= 0 ? 0.0 : Math.Clamp((double)Received / Total, 0.0, 1.0);
}
