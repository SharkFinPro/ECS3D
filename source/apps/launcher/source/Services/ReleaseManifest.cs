using System;
using System.Collections.Generic;

namespace ECS3DLauncher.Services;

public sealed record ManifestPackage(string File, Uri Url, string Sha256, long Size);

public sealed record ReleaseManifest(
    int Schema,
    string Channel,
    string Version,
    string Tag,
    string Commit,
    IReadOnlyDictionary<string, ManifestPackage> Platforms);