using System;

namespace ECS3DLauncher.Services;

// Release links are trusted only when they point at github.com over https on the default port.
public static class GitHubDownloadUrl
{
    private const string Host = "github.com";

    public static bool IsAcceptable(Uri uri) =>
        uri.IsAbsoluteUri
        && uri.Scheme == Uri.UriSchemeHttps
        && string.Equals(uri.Host, Host, StringComparison.OrdinalIgnoreCase)
        && uri.IsDefaultPort
        && uri.UserInfo.Length == 0
        && uri.Query.Length == 0
        && uri.Fragment.Length == 0;
}