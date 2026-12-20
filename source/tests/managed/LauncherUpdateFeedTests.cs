using System.Linq;
using System.Text.Json.Nodes;
using System.Threading;
using System.Threading.Tasks;
using ECS3DLauncher.Services;
using Xunit;

namespace ECS3DManagedTests;

public class LauncherUpdateFeedTests
{
  private const string ListUrl = "https://api.github.com/repos/SharkFinPro/ECS3D/releases?per_page=30";
  private const string Newest = "nightly-20261220.1";

  private static string ManifestUrl(string tag) => $"https://github.com/SharkFinPro/ECS3D/releases/download/{tag}/manifest.json";

  private static JsonObject Asset(string name, string url) => new() { ["name"] = name, ["browser_download_url"] = url };

  private static JsonObject Entry(string tag, bool draft = false, bool prerelease = true, bool withManifest = true)
  {
    var assets = new JsonArray { Asset("other.zip", "https://github.com/x/other.zip") };
    if (withManifest)
    {
      assets.Add(Asset("manifest.json", ManifestUrl(tag)));
    }

    return new JsonObject { ["tag_name"] = tag, ["draft"] = draft, ["prerelease"] = prerelease, ["assets"] = assets };
  }

  private static FakeUpdateHttp Rig(params JsonNode[] entries)
  {
    var http = new FakeUpdateHttp();
    http.Respond(ListUrl, new JsonArray(entries).ToJsonString());
    foreach (var tag in new[] { "nightly-20261219.26", Newest, "nightly-20261219.99" })
    {
      http.Respond(ManifestUrl(tag), ManifestSamples.Json(tag));
    }

    return http;
  }

  private static Task<FeedRelease?> Latest(FakeUpdateHttp http) =>
    new NightlyReleaseFeed(http).LatestAsync(CancellationToken.None);

  private static async Task<UpdateFeedException> Rejected(FakeUpdateHttp http) =>
    await Assert.ThrowsAsync<UpdateFeedException>(() => Latest(http));

  [Fact]
  public async Task LatestAsync_picks_the_greatest_id_whatever_the_list_order()
  {
    var http = Rig(Entry("nightly-20261219.99"), Entry(Newest), Entry("nightly-20261219.26"));
    var latest = await Latest(http);
    Assert.Equal(Newest, latest!.Tag);
    Assert.Equal(new[] { ListUrl, ManifestUrl(Newest) }, http.Requests);
  }

  [Fact]
  public async Task LatestAsync_skips_unusable_entries()
  {
    var http = Rig(
      Entry(Newest, draft: true),
      Entry(Newest, prerelease: false),
      Entry("v0.1.0"),
      Entry("nightly-20261220.007"),
      JsonValue.Create("text")!,
      new JsonObject { ["tag_name"] = 5, ["draft"] = false, ["prerelease"] = true },
      new JsonObject { ["tag_name"] = Newest, ["draft"] = "no", ["prerelease"] = true },
      Entry("nightly-20261219.26"));
    Assert.Equal("nightly-20261219.26", (await Latest(http))!.Tag);
  }

  [Fact]
  public async Task LatestAsync_takes_the_newer_entry_when_it_is_a_usable_release()
  {
    var http = Rig(Entry(Newest), Entry("nightly-20261219.26"));
    Assert.Equal(Newest, (await Latest(http))!.Tag);
  }

  [Fact]
  public async Task LatestAsync_returns_null_for_an_empty_list()
  {
    Assert.Null(await Latest(Rig()));
  }

  [Fact]
  public async Task LatestAsync_fails_without_a_manifest_asset()
  {
    var error = await Rejected(Rig(Entry("nightly-20261219.26", withManifest: false)));
    Assert.Contains("has no manifest.json", error.Message);
  }

  [Theory]
  [InlineData("missing")]
  [InlineData("object")]
  public async Task LatestAsync_fails_when_the_assets_are_missing_or_not_an_array(string shape)
  {
    var entry = Entry("nightly-20261219.26");
    if (shape == "missing")
    {
      entry.Remove("assets");
    }
    else
    {
      entry["assets"] = new JsonObject();
    }

    Assert.Contains("has no manifest.json", (await Rejected(Rig(entry))).Message);
  }

  [Fact]
  public async Task LatestAsync_fails_when_the_newest_release_lists_manifest_json_twice()
  {
    var entry = Entry("nightly-20261219.26");
    entry["assets"]!.AsArray().Add(Asset("manifest.json", ManifestUrl("nightly-20261219.26")));
    Assert.Contains("more than one manifest.json", (await Rejected(Rig(entry))).Message);
  }

  [Theory]
  [InlineData("http://github.com/SharkFinPro/ECS3D/releases/download/nightly-20261219.26/manifest.json")]
  [InlineData("file:///etc/passwd")]
  [InlineData("https://example.com/SharkFinPro/ECS3D/releases/download/nightly-20261219.26/manifest.json")]
  [InlineData("not a url")]
  public async Task LatestAsync_fails_when_the_manifest_link_is_not_usable(string url)
  {
    var entry = Entry("nightly-20261219.26");
    entry["assets"]![1]!["browser_download_url"] = url;
    var http = Rig(entry);
    var error = await Rejected(http);
    Assert.Contains("is not usable", error.Message);
    Assert.DoesNotContain(url, http.Requests);
  }

  [Fact]
  public async Task LatestAsync_fetches_the_url_the_asset_names()
  {
    var entry = Entry("nightly-20261219.26");
    var url = "https://github.com/SharkFinPro/ECS3D/releases/download/nightly-20261219.26/manifest.json?x";
    entry["assets"]![1]!["browser_download_url"] = ManifestUrl("nightly-20261219.26");
    var http = Rig(entry);
    await Latest(http);
    Assert.Equal(ManifestUrl("nightly-20261219.26"), http.Requests.Last());
    Assert.DoesNotContain(url, http.Requests);
  }

  [Fact]
  public async Task LatestAsync_fails_when_the_manifest_names_another_tag()
  {
    var http = Rig(Entry("nightly-20261219.26"));
    http.Respond(ManifestUrl("nightly-20261219.26"), ManifestSamples.Json("nightly-20261219.27"));
    Assert.Contains("describes", (await Rejected(http)).Message);
  }

  [Fact]
  public async Task LatestAsync_fails_when_the_manifest_is_for_another_channel()
  {
    var http = Rig(Entry("nightly-20261219.26"));
    http.Respond(ManifestUrl("nightly-20261219.26"), ManifestSamples.Json(channel: "stable"));
    Assert.Contains("describes stable", (await Rejected(http)).Message);
  }

  [Fact]
  public async Task LatestAsync_fails_when_a_package_url_points_at_another_release()
  {
    var http = Rig(Entry("nightly-20261219.26"));
    var text = ManifestSamples.Json().Replace("/download/nightly-20261219.26/ECS3D", "/download/nightly-20261218.1/ECS3D");
    http.Respond(ManifestUrl("nightly-20261219.26"), text);
    Assert.Contains("outside that release", (await Rejected(http)).Message);
  }

  [Fact]
  public async Task LatestAsync_fails_when_a_package_url_points_at_another_repository()
  {
    var http = Rig(Entry("nightly-20261219.26"));
    var text = ManifestSamples.Json().Replace("SharkFinPro/ECS3D", "Someone/Else");
    http.Respond(ManifestUrl("nightly-20261219.26"), text);
    Assert.Contains("outside that release", (await Rejected(http)).Message);
  }

  [Theory]
  [InlineData("{}")]
  [InlineData("not json")]
  [InlineData("""[{"tag_name":"a","tag_name":"b"}]""")]
  public async Task LatestAsync_fails_when_the_list_cannot_be_read(string body)
  {
    var http = new FakeUpdateHttp();
    http.Respond(ListUrl, body);
    Assert.Contains("release list could not be read", (await Rejected(http)).Message);
  }

  [Fact]
  public async Task LatestAsync_uses_the_repository_it_was_given()
  {
    var http = new FakeUpdateHttp();
    http.Respond("https://api.github.com/repos/Other/Repo/releases?per_page=30", "[]");
    Assert.Null(await new NightlyReleaseFeed(http, "Other/Repo").LatestAsync(CancellationToken.None));
  }

  [Theory]
  [InlineData("nightly-20261220.1", "nightly-20261219.99", true)]
  [InlineData("nightly-20261219.27", "nightly-20261219.26", true)]
  [InlineData("nightly-20261219.26", "nightly-20261219.26", false)]
  [InlineData("nightly-20261219.25", "nightly-20261219.26", false)]
  [InlineData("nightly-20261219.26", "dev", true)]
  [InlineData("garbage", "nightly-20261219.26", false)]
  [InlineData("garbage", "dev", false)]
  public void IsNewer_orders_by_build_id(string candidate, string installed, bool expected)
  {
    Assert.Equal(expected, new NightlyReleaseFeed(new FakeUpdateHttp()).IsNewer(candidate, installed));
  }

  [Fact]
  public void Only_the_nightly_channel_has_a_feed()
  {
    var http = new FakeUpdateHttp();
    var feed = Assert.IsType<NightlyReleaseFeed>(UpdateFeeds.For(UpdateChannel.Nightly, http));
    Assert.Equal(UpdateChannel.Nightly, feed.Channel);
    Assert.Null(UpdateFeeds.For(UpdateChannel.Stable, http));
  }
}