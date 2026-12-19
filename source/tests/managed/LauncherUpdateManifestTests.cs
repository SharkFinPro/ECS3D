using System.Text.Json.Nodes;
using ECS3DLauncher.Services;
using Xunit;

namespace ECS3DManagedTests;

public class LauncherUpdateManifestTests
{
  private const string LinuxFile = "ECS3D-nightly-20261219.26-linux-x64.tar.gz";
  private const string Release = "https://github.com/SharkFinPro/ECS3D/releases/download/nightly-20261219.26/";

  private static JsonObject Valid() => JsonNode.Parse(ManifestSamples.Json())!.AsObject();

  private static JsonObject Linux(JsonObject root) => root["platforms"]!["linux-x64"]!.AsObject();

  private static void Reject(JsonObject root, string expected)
  {
    var error = Assert.Throws<UpdateFeedException>(() => ReleaseManifestParser.Parse(root.ToJsonString()));
    Assert.Contains(expected, error.Message);
  }

  private static void RejectText(string json, string expected)
  {
    var error = Assert.Throws<UpdateFeedException>(() => ReleaseManifestParser.Parse(json));
    Assert.Contains(expected, error.Message);
  }

  [Fact]
  public void Parse_reads_a_real_manifest()
  {
    var manifest = ReleaseManifestParser.Parse(ManifestSamples.Json());
    Assert.Equal(1, manifest.Schema);
    Assert.Equal("nightly", manifest.Channel);
    Assert.Equal("0.1.0+nightly-20261219.26", manifest.Version);
    Assert.Equal("nightly-20261219.26", manifest.Tag);
    Assert.Equal(ManifestSamples.Commit, manifest.Commit);
    Assert.Equal(2, manifest.Platforms.Count);
    var linux = manifest.Platforms["linux-x64"];
    Assert.Equal(LinuxFile, linux.File);
    Assert.Equal(ManifestSamples.Sha.ToLowerInvariant(), linux.Sha256);
    Assert.Equal(34694924, linux.Size);
    Assert.Equal(Release + LinuxFile, linux.Url.ToString());
  }

  [Fact]
  public void Parse_ignores_unknown_fields()
  {
    var root = Valid();
    root["extra"] = 3;
    Linux(root)["note"] = "x";
    Assert.Equal("nightly", ReleaseManifestParser.Parse(root.ToJsonString()).Channel);
  }

  [Fact]
  public void Parse_accepts_a_github_host_in_any_case()
  {
    var root = Valid();
    Linux(root)["url"] = Release.Replace("github.com", "GitHub.com") + LinuxFile;
    Assert.Equal("github.com", ReleaseManifestParser.Parse(root.ToJsonString()).Platforms["linux-x64"].Url.Host);
  }

  [Theory]
  [InlineData("not json", "not valid JSON")]
  [InlineData("[]", "not a JSON object")]
  [InlineData("null", "not a JSON object")]
  [InlineData("""{"schema":1,"schema":1}""", "not valid JSON")]
  public void Parse_rejects_invalid_json_and_non_objects(string json, string expected)
  {
    RejectText(json, expected);
  }

  [Fact]
  public void Parse_rejects_a_duplicate_platform_key()
  {
    var json = ManifestSamples.Json().Replace("\"windows-x64\":{", "\"linux-x64\":{");
    RejectText(json, "not valid JSON");
  }

  [Fact]
  public void Parse_rejects_another_schema()
  {
    var root = Valid();
    root["schema"] = 2;
    Reject(root, "unsupported manifest schema 2");
  }

  [Fact]
  public void Parse_rejects_a_missing_schema()
  {
    var root = Valid();
    root.Remove("schema");
    Reject(root, "no schema number");
  }

  [Theory]
  [InlineData("\"1\"")]
  [InlineData("1.5")]
  public void Parse_rejects_a_schema_that_is_not_an_integer(string schema)
  {
    RejectText(ManifestSamples.Json().Replace("\"schema\":1", "\"schema\":" + schema), "no schema number");
  }

  [Theory]
  [InlineData("channel")]
  [InlineData("version")]
  [InlineData("tag")]
  [InlineData("commit")]
  public void Parse_rejects_a_missing_empty_or_numeric_text_field(string field)
  {
    var missing = Valid();
    missing.Remove(field);
    Reject(missing, $"field '{field}' must be a non-empty string");

    var empty = Valid();
    empty[field] = "";
    Reject(empty, $"field '{field}' must be a non-empty string");

    var number = Valid();
    number[field] = 4;
    Reject(number, $"field '{field}' must be a non-empty string");
  }

  [Fact]
  public void Parse_rejects_platforms_that_is_not_an_object()
  {
    var root = Valid();
    root["platforms"] = new JsonArray();
    Reject(root, "field 'platforms' must be an object");
  }

  [Fact]
  public void Parse_rejects_missing_platforms()
  {
    var root = Valid();
    root.Remove("platforms");
    Reject(root, "field 'platforms' must be an object");
  }

  [Fact]
  public void Parse_rejects_a_platform_that_is_not_an_object()
  {
    var root = Valid();
    root["platforms"]!["linux-x64"] = "nope";
    Reject(root, "platform 'linux-x64' must be an object");
  }

  [Theory]
  [InlineData("")]
  [InlineData("sub/file.zip")]
  [InlineData("sub\\file.zip")]
  public void Parse_rejects_a_file_name_with_a_path_or_nothing(string file)
  {
    var root = Valid();
    Linux(root)["file"] = file;
    Reject(root, file.Length == 0 ? "field 'file'" : "file name with a path in it");
  }

  [Theory]
  [InlineData(".")]
  [InlineData("..")]
  [InlineData("a:b.zip")]
  [InlineData("a\u0000b.zip")]
  [InlineData("name.")]
  [InlineData("name ")]
  public void Parse_rejects_an_unsafe_file_name(string file)
  {
    var root = Valid();
    Linux(root)["file"] = file;
    Reject(root, "unsafe file name");
  }

  [Fact]
  public void Parse_rejects_a_url_that_does_not_end_in_the_file_name()
  {
    var root = Valid();
    Linux(root)["url"] = Release + "other.tar.gz";
    Reject(root, "does not end in its file name");
  }

  [Theory]
  [InlineData("http://github.com/SharkFinPro/ECS3D/releases/download/nightly-20261219.26/" + LinuxFile)]
  [InlineData("https://example.com/SharkFinPro/ECS3D/releases/download/nightly-20261219.26/" + LinuxFile)]
  [InlineData("https://github.com.evil.example/nightly-20261219.26/" + LinuxFile)]
  [InlineData("https://user@github.com/SharkFinPro/ECS3D/releases/download/nightly-20261219.26/" + LinuxFile)]
  [InlineData("https://github.com:8443/SharkFinPro/ECS3D/releases/download/nightly-20261219.26/" + LinuxFile)]
  [InlineData("https://github.com/SharkFinPro/ECS3D/releases/download/nightly-20261219.26/" + LinuxFile + "?x=1")]
  [InlineData("https://github.com/SharkFinPro/ECS3D/releases/download/nightly-20261219.26/" + LinuxFile + "#frag")]
  [InlineData("/releases/download/t/" + LinuxFile)]
  public void Parse_rejects_a_url_that_is_not_plain_https_github(string url)
  {
    var root = Valid();
    Linux(root)["url"] = url;
    Reject(root, "not a plain https github.com address");
  }

  [Fact]
  public void Parse_rejects_a_missing_or_non_string_url()
  {
    var missing = Valid();
    Linux(missing).Remove("url");
    Reject(missing, "field 'url' of platform 'linux-x64'");

    var number = Valid();
    Linux(number)["url"] = 5;
    Reject(number, "field 'url' of platform 'linux-x64'");
  }

  [Theory]
  [InlineData("abc")]
  [InlineData("zzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzz")]
  [InlineData("0123456789abcdef0123456789abcdef0123456789abcdef0123456789abcde")]
  [InlineData("0123456789abcdef0123456789abcdef0123456789abcdef0123456789abcdef0")]
  public void Parse_rejects_a_bad_sha256(string sha)
  {
    var root = Valid();
    Linux(root)["sha256"] = sha;
    Reject(root, "64 hex characters");
  }

  [Fact]
  public void Parse_rejects_an_empty_sha256()
  {
    var root = Valid();
    Linux(root)["sha256"] = "";
    Reject(root, "field 'sha256'");
  }

  [Theory]
  [InlineData(0)]
  [InlineData(-5)]
  public void Parse_rejects_a_size_that_is_not_positive(int size)
  {
    var root = Valid();
    Linux(root)["size"] = size;
    Reject(root, "size that is not a positive integer");
  }

  [Fact]
  public void Parse_rejects_a_missing_size()
  {
    var root = Valid();
    Linux(root).Remove("size");
    Reject(root, "size that is not a positive integer");
  }

  [Theory]
  [InlineData("\"big\"")]
  [InlineData("1.5")]
  public void Parse_rejects_a_size_that_is_not_an_integer(string size)
  {
    RejectText(ManifestSamples.Json().Replace("\"size\":34694924", "\"size\":" + size), "size that is not a positive integer");
  }
}