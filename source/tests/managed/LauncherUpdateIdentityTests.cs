using System.Runtime.InteropServices;
using ECS3DLauncher.Services;
using Xunit;

namespace ECS3DManagedTests;

public class LauncherUpdateIdentityTests
{
  [Fact]
  public void TryParseTag_accepts_a_run_of_nine_digits()
  {
    Assert.True(NightlyBuildId.TryParseTag("nightly-20261219.999999999", out var id));
    Assert.Equal(999999999, id.Run);
  }

  [Fact]
  public void TryParseTag_accepts_a_nightly_tag()
  {
    Assert.True(NightlyBuildId.TryParseTag("nightly-20261219.31", out var id));
    Assert.Equal(new NightlyBuildId(20261219, 31), id);
    Assert.Equal("nightly-20261219.31", id.Tag);
  }

  [Theory]
  [InlineData("nightly-2026121.1")]
  [InlineData("nightly-20261219.0")]
  [InlineData("nightly-20261219.")]
  [InlineData("nightly-20261219.1x")]
  [InlineData("nightly-20261219.007")]
  [InlineData("nightly-2026121\u06611.1")]
  [InlineData("nightly-2026121\u0661.1")]
  [InlineData(" nightly-20261219.1")]
  [InlineData("Nightly-20261219.1")]
  [InlineData("nightly-20261219.1234567890")]
  [InlineData("nightly-20261219.-1")]
  [InlineData("nightly-\u066120261219.1")]
  [InlineData("nightly-20261219.\u0661")]
  [InlineData("v0.1.0")]
  [InlineData("")]
  [InlineData(null)]
  public void TryParseTag_rejects_malformed_tags(string? tag)
  {
    Assert.False(NightlyBuildId.TryParseTag(tag, out _));
  }

  [Fact]
  public void Ordering_prefers_the_date_then_the_run()
  {
    var older = new NightlyBuildId(20261219, 99);
    var newer = new NightlyBuildId(20261220, 1);
    Assert.True(newer > older);
    Assert.True(older < newer);
    Assert.True(new NightlyBuildId(20261219, 3) > new NightlyBuildId(20261219, 2));
    var same = new NightlyBuildId(20261219, 2);
    var copy = new NightlyBuildId(20261219, 2);
    Assert.True(same >= copy);
    Assert.True(same <= copy);
    Assert.False(same > copy);
    Assert.Equal(0, new NightlyBuildId(20261219, 2).CompareTo(new NightlyBuildId(20261219, 2)));
  }

  [Theory]
  [InlineData(HostOs.Windows, Architecture.X64, "windows-x64")]
  [InlineData(HostOs.Linux, Architecture.X64, "linux-x64")]
  [InlineData(HostOs.MacOs, Architecture.Arm64, "macos-arm64")]
  public void PackagePlatform_names_the_supported_pairs(HostOs os, Architecture architecture, string expected)
  {
    Assert.Equal(expected, PackagePlatform.For(os, architecture));
  }

  [Theory]
  [InlineData(HostOs.Windows, Architecture.Arm64)]
  [InlineData(HostOs.Linux, Architecture.Arm64)]
  [InlineData(HostOs.MacOs, Architecture.X64)]
  [InlineData(HostOs.Linux, Architecture.X86)]
  public void PackagePlatform_has_no_name_for_other_pairs(HostOs os, Architecture architecture)
  {
    Assert.Null(PackagePlatform.For(os, architecture));
  }

  [Fact]
  public void Channels_list_nightly_available_and_stable_not()
  {
    Assert.Equal(2, UpdateChannels.All.Count);
    Assert.True(UpdateChannels.Info(UpdateChannel.Nightly).Available);
    Assert.False(UpdateChannels.Info(UpdateChannel.Stable).Available);
    Assert.Equal("Nightly", UpdateChannels.Info(UpdateChannel.Nightly).DisplayName);
    Assert.Equal("stable", UpdateChannels.Key(UpdateChannel.Stable));
  }

  [Theory]
  [InlineData("nightly", true, UpdateChannel.Nightly)]
  [InlineData("stable", true, UpdateChannel.Stable)]
  [InlineData("Nightly", false, UpdateChannel.Nightly)]
  [InlineData("", false, UpdateChannel.Nightly)]
  [InlineData(null, false, UpdateChannel.Nightly)]
  public void Channel_keys_parse_exactly(string? key, bool parsed, UpdateChannel expected)
  {
    Assert.Equal(parsed, UpdateChannels.TryParse(key, out var channel));
    Assert.Equal(expected, channel);
  }
}
