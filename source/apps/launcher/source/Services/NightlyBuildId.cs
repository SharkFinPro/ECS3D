using System;
using System.Globalization;

namespace ECS3DLauncher.Services;

// The date and run number a nightly tag carries; SemVer ignores that build metadata, so nightlies order by this.
public readonly record struct NightlyBuildId(int Date, int Run) : IComparable<NightlyBuildId>
{
    private const string Prefix = "nightly-";
    private const int DateDigits = 8;
    private const int MaxRunDigits = 9;

    public string Tag => string.Create(CultureInfo.InvariantCulture, $"{Prefix}{Date:D8}.{Run}");

    public static bool TryParseTag(string? tag, out NightlyBuildId id)
    {
        id = default;
        if (tag is null || !tag.StartsWith(Prefix, StringComparison.Ordinal))
        {
            return false;
        }

        var body = tag.AsSpan(Prefix.Length);
        var dot = body.IndexOf('.');
        if (dot != DateDigits)
        {
            return false;
        }

        var runText = body[(dot + 1)..];
        if (!IsDigits(body[..dot]) || !IsDigits(runText) || runText.Length > MaxRunDigits)
        {
            return false;
        }

        if (runText[0] == '0')
        {
            return false;
        }

        var run = int.Parse(runText, NumberStyles.None, CultureInfo.InvariantCulture);
        id = new NightlyBuildId(int.Parse(body[..dot], NumberStyles.None, CultureInfo.InvariantCulture), run);
        return true;
    }

    private static bool IsDigits(ReadOnlySpan<char> text)
    {
        if (text.IsEmpty)
        {
            return false;
        }

        foreach (var c in text)
        {
            if (!char.IsAsciiDigit(c))
            {
                return false;
            }
        }

        return true;
    }

    public int CompareTo(NightlyBuildId other)
    {
        var byDate = Date.CompareTo(other.Date);
        return byDate != 0 ? byDate : Run.CompareTo(other.Run);
    }

    public static bool operator <(NightlyBuildId left, NightlyBuildId right) => left.CompareTo(right) < 0;

    public static bool operator >(NightlyBuildId left, NightlyBuildId right) => left.CompareTo(right) > 0;

    public static bool operator <=(NightlyBuildId left, NightlyBuildId right) => left.CompareTo(right) <= 0;

    public static bool operator >=(NightlyBuildId left, NightlyBuildId right) => left.CompareTo(right) >= 0;
}